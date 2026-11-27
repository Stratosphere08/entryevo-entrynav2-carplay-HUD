#include <atomic>
#include <chrono>
#include <cstdint>
#include <deque>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "f54_most_sink.h"

namespace {

int failures = 0;
void check(bool condition, const char* name) {
  if (!condition) {
    ++failures;
    std::cerr << "FAIL: " << name << '\n';
  }
}

entryevo::F54DisplayFrame guidance() {
  entryevo::F54DisplayFrame frame;
  frame.kind = entryevo::F54FrameKind::kGuidance;
  frame.generation = 1;
  frame.guidance.has_maneuver = true;
  frame.guidance.maneuver_type = 6;
  frame.guidance.distance_text = "120";
  frame.guidance.display_distance_unit = 1;
  frame.guidance.road = "Test Road";
  frame.guidance.lanes = "0/1000/0;2/90/90";
  return frame;
}

struct AutoTransport : entryevo::VmostTransport {
  explicit AutoTransport(bool absent_hud = false)
      : no_hud(absent_hud), opens(0), closes(0), draw_acks(0), clear_acks(0) {}
  const bool no_hud;
  std::atomic<int> opens;
  std::atomic<int> closes;
  std::atomic<int> draw_acks;
  std::atomic<int> clear_acks;
  bool opened = false;
  std::deque<entryevo::VmostMessage> incoming;
  std::string error_text;

  bool open() override { ++opens; opened = true; return true; }
  int send(const entryevo::VmostMessage& request) override {
    if (!opened) return -1;
    entryevo::VmostMessage answer;
    answer.address = 0x1234;
    answer.fblock = request.fblock;
    answer.instance = request.instance;
    answer.function = request.function;
    answer.operation = entryevo::kMostOpResultAck;
    answer.data = request.data;
    if (request.fblock == 0x02) {
      answer.operation = entryevo::kMostOpStatus;
      answer.data = no_hud ? std::vector<std::uint8_t>{0x01, 0x00, 0x02, 0x00}
                           : std::vector<std::uint8_t>{0x12, 0x34, 0x82, 0x00};
    } else if (request.function == 0x0c04) {
      if (request.data.size() == 2 && request.data[1] == 5) {
        answer.data = {0x00, 0x05, 0x00, 0x78, 0x00, 0x48};  // 120x72
      } else {
        answer.operation = entryevo::kMostOpErrorAck;
        answer.data = {0x00, 0x01};
      }
    } else if (request.function == 0x0204 && request.data.size() == 3 &&
               request.data[2] == 0) {
      ++clear_acks;
    } else {
      ++draw_acks;
    }
    incoming.push_back(answer);
    return 0;
  }
  int shadow(std::uint8_t, std::uint8_t, bool) override { return 0; }
  int pump(int) override { return opened ? 0 : -1; }
  bool next(entryevo::VmostMessage* message) override {
    if (incoming.empty()) return false;
    *message = incoming.front();
    incoming.pop_front();
    return true;
  }
  void close() override { ++closes; opened = false; }
  const std::string& error() const override { return error_text; }
};

bool wait_for(entryevo::F54MostSink& sink, bool drawn, bool failed,
              int timeout_ms = 4000) {
  const std::chrono::steady_clock::time_point deadline =
      std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
  while (std::chrono::steady_clock::now() < deadline) {
    if (sink.drawn() == drawn && sink.failed() == failed &&
        (failed || sink.layout().output_enabled)) {
      return true;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  std::cerr << "WAIT drawn=" << sink.drawn() << " failed=" << sink.failed()
            << " running=" << sink.worker_running() << " layout="
            << sink.layout().output_enabled << " reason=" << sink.layout().reason
            << '\n';
  return false;
}

void lifecycle() {
  std::unique_ptr<AutoTransport> transport(new AutoTransport());
  AutoTransport* const observed = transport.get();
  entryevo::F54MostSink sink(std::unique_ptr<entryevo::VmostTransport>(
      std::move(transport)));
  check(observed->opens == 0 && !sink.worker_running(),
        "constructing sink performs no transport work");
  check(sink.emit(guidance()), "first frame queued");
  check(wait_for(sink, true, false) && sink.worker_running() &&
            observed->opens == 1 && observed->draw_acks >= 8,
        "worker probes 0xC04 and completes draw on channel 0");
  for (int i = 0; i < 100; ++i) {
    entryevo::F54DisplayFrame update = guidance();
    update.guidance.distance_text = std::to_string(120 + i);
    check(sink.emit(update), "bounded producer remains nonblocking");
  }
  entryevo::F54DisplayFrame clear = guidance();
  clear.kind = entryevo::F54FrameKind::kClear;
  check(sink.emit(clear), "clear replaces queued distance updates");
  check(wait_for(sink, false, false), "route-end clear acknowledged");
  sink.stop();
  check(!sink.worker_running() && observed->closes == 1 && !sink.emit(guidance()),
        "stop joins worker closes transport and rejects new frames");
  sink.stop();
  check(observed->closes == 1, "repeated stop is idempotent");
}

void stop_clears_owned_output() {
  std::unique_ptr<AutoTransport> transport(new AutoTransport());
  AutoTransport* const observed = transport.get();
  {
    entryevo::F54MostSink sink(std::unique_ptr<entryevo::VmostTransport>(
        std::move(transport)));
    sink.emit(guidance());
    check(wait_for(sink, true, false), "output ready before stop");
    sink.stop();
    check(!sink.worker_running() && !sink.drawn() &&
              observed->clear_acks >= 1 && observed->closes == 1,
          "stop performs bounded owned clear before disconnect");
  }
}

void absent_hud_is_final() {
  std::unique_ptr<AutoTransport> transport(new AutoTransport(true));
  AutoTransport* const observed = transport.get();
  entryevo::F54MostSink sink(std::unique_ptr<entryevo::VmostTransport>(
      std::move(transport)));
  sink.emit(guidance());
  check(wait_for(sink, false, true) && !sink.layout().output_enabled &&
            !sink.emit(guidance()),
        "absent HUDTerminal permanently disables sink without drawing");
  sink.stop();
  check(!sink.worker_running() && observed->closes == 1,
        "failed worker still joins and closes");
}

}  // namespace

int main() {
  lifecycle();
  stop_clears_owned_output();
  absent_hud_is_final();
  if (failures == 0) std::cout << "PASS F54 MOST sink thread and clear lifecycle\n";
  return failures == 0 ? 0 : 1;
}
