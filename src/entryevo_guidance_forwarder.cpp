// Independent guidance forwarder from the EntryNav2 process architecture.
// CARPLAY sends loopback UDP; this process exclusively owns vmostclient.

#include "entryevo_guidance_udp.h"
#include "entryevo_vmost.h"
#include "f54_most_sink.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>

namespace {

volatile sig_atomic_t stop_requested = 0;
// Only clear as an emergency fallback if CARPLAY crashes or drops without
// sending guiding=0; normal long straights / red lights can stay quiet >60s.
const std::uint64_t kGuidanceStaleMs = 180000;
const std::uint64_t kClearVerifyMs = 450;
const std::uint64_t kMostReconnectMs = 2000;

void request_stop(int) { stop_requested = 1; }

std::uint64_t monotonic_ms() {
  return static_cast<std::uint64_t>(
      std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::steady_clock::now().time_since_epoch()).count());
}

void log_line(const std::string& line) {
  const int fd = open("/tmp/entryevo-guidance-forwarder.log",
                      O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
  if (fd < 0) return;
  char bounded[1200];
  const int count = snprintf(bounded, sizeof(bounded), "%s\n", line.c_str());
  if (count > 0) {
    const std::size_t size = static_cast<std::size_t>(count) < sizeof(bounded)
                                 ? static_cast<std::size_t>(count)
                                 : sizeof(bounded) - 1;
    (void)write(fd, bounded, size);
  }
  close(fd);
}

int open_receiver() {
  const int fd = socket(AF_INET, SOCK_DGRAM, 0);
  if (fd < 0) return -1;
  sockaddr_in address;
  std::memset(&address, 0, sizeof(address));
  address.sin_family = AF_INET;
  address.sin_port = htons(entryevo::kEntryEvoGuidanceUdpPort);
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (bind(fd, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) < 0) {
    close(fd);
    return -1;
  }
  return fd;
}

entryevo::SessionToken ready_session(entryevo::AcquisitionSession* session) {
  const entryevo::SessionToken token = session->begin_identify();
  session->mark_declaration_patched(token);
  session->mark_identify_accepted(token);
  session->mark_authentication_succeeded(token);
  return token;
}

bool start_most_sink(std::unique_ptr<entryevo::F54MostSink>* sink_out,
                     std::unique_ptr<entryevo::F54GuidanceOutput>* output_out) {
  output_out->reset();
  if (*sink_out) {
    (*sink_out)->stop();
    sink_out->reset();
  }
  std::unique_ptr<entryevo::F54MostSink> sink(new entryevo::F54MostSink(
      std::unique_ptr<entryevo::VmostTransport>(
          new entryevo::EntryEvoVmostTransport())));
  std::unique_ptr<entryevo::F54GuidanceOutput> output(
      new entryevo::F54GuidanceOutput(*sink));
  // Registry and C04 discovery only. With no owned output this cannot erase OEM
  // content, and it prevents the layout/first-navigation-frame deadlock.
  entryevo::F54DisplayFrame probe;
  probe.kind = entryevo::F54FrameKind::kClear;
  if (!sink->emit(probe)) {
    sink->stop();
    return false;
  }
  *sink_out = std::move(sink);
  *output_out = std::move(output);
  return true;
}

}  // namespace

int main() {
  struct sigaction action;
  std::memset(&action, 0, sizeof(action));
  action.sa_handler = request_stop;
  sigemptyset(&action.sa_mask);
  sigaction(SIGINT, &action, nullptr);
  sigaction(SIGTERM, &action, nullptr);
  signal(SIGHUP, SIG_IGN);

  const int receiver = open_receiver();
  if (receiver < 0) {
    log_line("forwarder UDP bind failed errno=" + std::to_string(errno));
    return 1;
  }

  entryevo::AcquisitionSession session;
  const entryevo::SessionToken token = ready_session(&session);
  std::unique_ptr<entryevo::F54MostSink> sink;
  std::unique_ptr<entryevo::F54GuidanceOutput> output;
  std::uint64_t reconnect_at = 0;

  if (!start_most_sink(&sink, &output)) {
    log_line("forwarder initial MOST start failed; will auto-retry");
    reconnect_at = monotonic_ms() + kMostReconnectMs;
  }

  bool guidance_active = false;
  bool have_latest_view = false;
  entryevo::GuidanceView latest_view;
  std::uint64_t last_guidance_at = 0;
  std::uint64_t clear_verify_at = 0;
  std::string last_reason;
  bool last_drawn = false;
  int result = 0;
  log_line("forwarder ready; loopback UDP receiver active");

  while (!stop_requested) {
    pollfd input;
    input.fd = receiver;
    input.events = POLLIN;
    input.revents = 0;
    const int ready = poll(&input, 1, 100);
    if (ready < 0 && errno != EINTR) {
      log_line("forwarder UDP poll failed errno=" + std::to_string(errno));
      result = 1;
      break;
    }

    const std::uint64_t now = monotonic_ms();

    if (!sink && reconnect_at != 0 && now >= reconnect_at) {
      if (start_most_sink(&sink, &output)) {
        reconnect_at = 0;
        last_reason.clear();
        last_drawn = false;
        log_line("MOST sink reconnected after standby/disconnect");
      } else {
        reconnect_at = now + kMostReconnectMs;
      }
    }

    if (ready > 0 && (input.revents & POLLIN) != 0) {
      char bytes[1401];
      sockaddr_in source;
      socklen_t source_size = sizeof(source);
      std::memset(&source, 0, sizeof(source));
      const ssize_t count = recvfrom(
          receiver, bytes, sizeof(bytes), 0,
          reinterpret_cast<sockaddr*>(&source), &source_size);
      if (count > 0 && count <= 1400 && source.sin_family == AF_INET &&
          source.sin_addr.s_addr == htonl(INADDR_LOOPBACK)) {
        entryevo::GuidanceDatagram datagram;
        std::string error;
        entryevo::GuidanceView view;
        if (entryevo::decode_guidance_datagram(
                std::string(bytes, static_cast<std::size_t>(count)), &datagram,
                &error) &&
            entryevo::guidance_view_from_datagram(datagram, now, &view)) {
          const bool was_active = guidance_active;
          guidance_active = datagram.guiding;
          if (guidance_active) {
            last_guidance_at = now;
            clear_verify_at = 0;
            latest_view = view;
            have_latest_view = true;
          } else {
            have_latest_view = false;
          }
          bool accepted = false;
          if (sink && output) {
            output->set_layout(sink->layout());
            accepted = output->update(token, session, view);
            if (!guidance_active && (was_active || sink->drawn())) {
              clear_verify_at = now + kClearVerifyMs;
            }
          }
          char line[192];
          snprintf(line, sizeof(line),
                   "datagram guiding=%u output=%d drawn=%d",
                   datagram.guiding ? 1U : 0U, accepted ? 1 : 0,
                   (sink && sink->drawn()) ? 1 : 0);
          log_line(line);
        }
      }
    }

    if (guidance_active && now >= last_guidance_at &&
        now - last_guidance_at >= kGuidanceStaleMs) {
      if (sink && output) {
        entryevo::GuidanceView ended;
        (void)output->update(token, session, ended);
        clear_verify_at = now + kClearVerifyMs;
      }
      guidance_active = false;
      have_latest_view = false;
      log_line("guidance datagrams stale; owned output cleared");
    }

    if (sink && output && !guidance_active && clear_verify_at != 0 &&
        now >= clear_verify_at) {
      clear_verify_at = 0;
      entryevo::F54DisplayFrame clear_pulse;
      clear_pulse.kind = entryevo::F54FrameKind::kClear;
      clear_pulse.handles = sink->layout().handles;
      (void)sink->emit(clear_pulse);
      log_line("follow-up HUD clear verification sent");
    }

    if (sink && output) {
      const entryevo::F54LayoutDecision layout = sink->layout();
      output->set_layout(layout);
      // If we reconnected from standby and already have an active guidance
      // frame cached, replay it immediately once MOST layout becomes ready.
      if (guidance_active && have_latest_view && layout.output_enabled &&
          !sink->drawn()) {
        (void)output->update(token, session, latest_view);
      }
      const bool drawn = sink->drawn();
      if (layout.reason != last_reason || drawn != last_drawn) {
        char line[1024];
        snprintf(line, sizeof(line), "most drawn=%d failed=%d %s",
                 drawn ? 1 : 0, sink->failed() ? 1 : 0,
                 layout.reason.c_str());
        log_line(line);
        last_reason = layout.reason;
        last_drawn = drawn;
      }
      if (sink->failed()) {
        log_line("MOST sink stopped/failed (standby or bus reset); scheduling reconnect");
        output.reset();
        sink->stop();
        sink.reset();
        clear_verify_at = 0;
        reconnect_at = now + kMostReconnectMs;
      }
    }
  }

  if (sink && output) {
    (void)output->clear(token);
    output.reset();
    sink->stop();
    sink.reset();
  }
  close(receiver);
  log_line("forwarder stopped");
  return result;
}
