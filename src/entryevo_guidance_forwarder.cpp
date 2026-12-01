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

  entryevo::F54MostSink sink(std::unique_ptr<entryevo::VmostTransport>(
      new entryevo::EntryEvoVmostTransport()));
  entryevo::AcquisitionSession session;
  const entryevo::SessionToken token = ready_session(&session);
  entryevo::F54GuidanceOutput output(sink);

  // Registry and C04 discovery only. With no owned output this cannot erase OEM
  // content, and it prevents the layout/first-navigation-frame deadlock.
  entryevo::F54DisplayFrame probe;
  probe.kind = entryevo::F54FrameKind::kClear;
  if (!sink.emit(probe)) {
    log_line("forwarder could not start its MOST worker");
    close(receiver);
    return 1;
  }

  bool guidance_active = false;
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
        const std::uint64_t now = monotonic_ms();
        if (entryevo::decode_guidance_datagram(
                std::string(bytes, static_cast<std::size_t>(count)), &datagram,
                &error) &&
            entryevo::guidance_view_from_datagram(datagram, now, &view)) {
          output.set_layout(sink.layout());
          const bool was_active = guidance_active;
          const bool accepted = output.update(token, session, view);
          guidance_active = datagram.guiding;
          if (guidance_active) {
            last_guidance_at = now;
            clear_verify_at = 0;
          } else if (was_active || sink.drawn()) {
            // Schedule a follow-up clear verification pulse in case the first
            // clear batch raced with an in-flight draw or dropped on MOST.
            clear_verify_at = now + kClearVerifyMs;
          }
          char line[192];
          snprintf(line, sizeof(line),
                   "datagram guiding=%u output=%d drawn=%d",
                   datagram.guiding ? 1U : 0U, accepted ? 1 : 0,
                   sink.drawn() ? 1 : 0);
          log_line(line);
        }
      }
    }

    const std::uint64_t now = monotonic_ms();
    if (guidance_active && now >= last_guidance_at &&
        now - last_guidance_at >= kGuidanceStaleMs) {
      entryevo::GuidanceView ended;
      (void)output.update(token, session, ended);
      guidance_active = false;
      clear_verify_at = now + kClearVerifyMs;
      log_line("guidance datagrams stale; owned output cleared");
    }

    if (!guidance_active && clear_verify_at != 0 && now >= clear_verify_at) {
      clear_verify_at = 0;
      entryevo::F54DisplayFrame clear_pulse;
      clear_pulse.kind = entryevo::F54FrameKind::kClear;
      clear_pulse.handles = sink.layout().handles;
      (void)sink.emit(clear_pulse);
      log_line("follow-up HUD clear verification sent");
    }

    output.set_layout(sink.layout());
    const entryevo::F54LayoutDecision layout = sink.layout();
    const bool drawn = sink.drawn();
    if (layout.reason != last_reason || drawn != last_drawn) {
      char line[1024];
      snprintf(line, sizeof(line), "most drawn=%d failed=%d %s",
               drawn ? 1 : 0, sink.failed() ? 1 : 0,
               layout.reason.c_str());
      log_line(line);
      last_reason = layout.reason;
      last_drawn = drawn;
    }
    if (sink.failed()) {
      result = 1;
      break;
    }
  }

  (void)output.clear(token);
  sink.stop();
  close(receiver);
  log_line("forwarder stopped");
  return result;
}
