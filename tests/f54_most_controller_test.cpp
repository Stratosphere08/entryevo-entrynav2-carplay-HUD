#include <cstdio>
#include <deque>
#include <string>
#include <vector>

#include "f54_most_controller.h"

namespace {

int failures = 0;

void check(bool condition, const char* message) {
  if (!condition) {
    std::fprintf(stderr, "FAIL: %s\n", message);
    ++failures;
  }
}

class FakeVmostTransport : public entryevo::VmostTransport {
 public:
  bool open_ok = true;
  bool answer_registry = true;
  bool include_kombi = true;
  bool answer_sizes = true;
  bool answer_draws = true;

  std::vector<entryevo::VmostMessage> sent;
  int flush_count = 0;
  std::deque<entryevo::VmostMessage> inbox;

  bool open() override {
    if (!open_ok) {
      err_ = "open refused";
      return false;
    }
    return true;
  }

  int shadow(std::uint8_t, std::uint8_t, bool) override { return 0; }

  int send(const entryevo::VmostMessage& message) override {
    sent.push_back(message);
    if (message.fblock == 0x02 && message.function == 0x0a01 && answer_registry) {
      entryevo::VmostMessage reply;
      reply.address = 0x0100;
      reply.fblock = 0x02;
      reply.instance = 0x00;
      reply.function = 0x0a01;
      reply.operation = entryevo::kMostOpStatus;
      reply.data = {0x01, 0x01, 0x82, 0x00};
      if (include_kombi) {
        reply.data.insert(reply.data.end(), {0x01, 0x02, 0x82, 0x02});
      }
      inbox.push_back(reply);
    } else if (message.fblock == 0x82 && message.function == 0x0c04 &&
               answer_sizes) {
      entryevo::VmostMessage reply;
      reply.address = message.address;
      reply.fblock = 0x82;
      reply.instance = message.instance;
      reply.function = 0x0c04;
      reply.operation = entryevo::kMostOpResultAck;
      reply.data = {0x00, 0x05, 0x00, 0x78, 0x00, 0x48};  // 120x72
      inbox.push_back(reply);
    } else if (message.fblock == 0x82 && answer_draws) {
      entryevo::VmostMessage reply;
      reply.address = message.address;
      reply.fblock = 0x82;
      reply.instance = message.instance;
      reply.function = message.function;
      reply.operation = entryevo::kMostOpResultAck;
      reply.data = message.data;
      inbox.push_back(reply);
    }
    return 0;
  }

  int flush_packetizer(std::uint16_t addr, std::uint8_t fb, std::uint8_t inst,
                       std::uint16_t fkt, std::uint32_t op) override {
    ++flush_count;
    check(fb == 0x82 && fkt == 0x0300 && op == 0,
          "flush_packetizer targets 0x82 0x0300 op=0");
    if (answer_draws) {
      entryevo::VmostMessage tx_ok;
      tx_ok.address = 0x0100;
      tx_ok.fblock = 0xf1;
      tx_ok.instance = 0x06;
      tx_ok.function = 0x001;
      tx_ok.operation = entryevo::kMostOpStatus;
      tx_ok.data = {0x01, static_cast<std::uint8_t>(addr >> 8),
                    static_cast<std::uint8_t>(addr), fb, inst, 0x03, 0x00, 0x00};
      inbox.push_back(tx_ok);
    }
    return 0;
  }

  int pump(int) override { return 0; }

  bool next(entryevo::VmostMessage* message) override {
    if (inbox.empty()) return false;
    *message = inbox.front();
    inbox.pop_front();
    return true;
  }

  void close() override {}
  const std::string& error() const override { return err_; }

 private:
  std::string err_;
};

entryevo::F54DisplayFrame sample_frame() {
  entryevo::F54DisplayFrame f;
  f.kind = entryevo::F54FrameKind::kGuidance;
  f.terminal = 0x82;
  f.instance = 0;
  f.guidance.state = entryevo::RouteState::kActive;
  f.guidance.has_maneuver = true;
  f.guidance.maneuver_type = 6;
  f.guidance.distance_m = 200;
  f.guidance.distance_text = "200";
  f.guidance.display_distance_unit = 1;
  f.guidance.road = "MAIN ST";
  f.guidance.lanes = "0/1000/0;2/90/90";
  return f;
}

void test_packetizer_dual_terminal() {
  FakeVmostTransport transport;
  entryevo::F54MostController ctrl(transport);

  check(ctrl.submit(sample_frame()), "guidance frame accepted");
  std::uint64_t t = 100;
  for (int i = 0; i < 60 && !ctrl.drawn() && !ctrl.failed(); ++i) {
    ctrl.tick(t);
    t += 50;
  }
  check(!ctrl.failed() && ctrl.drawn(), "Packetizer dual-terminal draw succeeds");
  check(ctrl.has_hud() && ctrl.hud_host() == 0x0101, "HUD 82/00 discovered");
  check(ctrl.has_kombi() && ctrl.kombi_host() == 0x0102, "KOMBI 82/02 discovered");
  check(transport.flush_count >= 4, "vmostMostPacketizerFlush invoked for probe & draw");

  bool channels_valid = true;
  bool all_hud_op6 = true;
  bool drew_hud = false;
  bool drew_kombi = false;

  for (const entryevo::VmostMessage& m : transport.sent) {
    if (m.fblock == 0x02) {
      if (m.channel != 0) channels_valid = false;
    } else if (m.fblock == 0x82) {
      if (m.channel != 2) channels_valid = false;
      if (m.operation != entryevo::kMostOpStartResultAck) all_hud_op6 = false;
      if (m.function == 0x021d && m.instance == 0x00) drew_hud = true;
      if (m.function == 0x021d && m.instance == 0x02) drew_kombi = true;
    }
  }
  check(channels_valid, "Registry uses channel 0 and HUDTerminal uses Packetizer channel 2");
  check(all_hud_op6, "every HUDTerminal call uses op 6 (StartResultAck)");
  check(drew_hud && drew_kombi, "polygons drawn to both 82/00 HUD and 82/02 KOMBI");

  entryevo::F54DisplayFrame clr = sample_frame();
  clr.kind = entryevo::F54FrameKind::kClear;
  check(ctrl.submit(clr), "clear submitted");
  for (int i = 0; i < 40 && ctrl.drawn() && !ctrl.failed(); ++i) {
    ctrl.tick(t);
    t += 50;
  }
  check(!ctrl.failed() && !ctrl.drawn(), "clear completed cleanly");
}

void test_fallback_when_c04_unanswered() {
  FakeVmostTransport transport;
  transport.include_kombi = false;
  transport.answer_sizes = false;
  entryevo::F54MostController ctrl(transport);

  check(ctrl.submit(sample_frame()), "frame submitted");
  std::uint64_t t = 100;
  for (int i = 0; i < 80 && !ctrl.drawn() && !ctrl.failed(); ++i) {
    ctrl.tick(t);
    t += 50;
  }
  check(!ctrl.failed() && ctrl.drawn(),
        "controller falls back to MINI F54 defaults when 0xC04 times out");
}

void test_startup_clear_probe_enables_layout() {
  FakeVmostTransport transport;
  transport.include_kombi = false;
  entryevo::F54MostController ctrl(transport);

  // Mirrors entryevo_guidance_forwarder startup: submit kClear before any
  // guidance frame arrives so layout().output_enabled becomes true.
  entryevo::F54DisplayFrame probe;
  probe.kind = entryevo::F54FrameKind::kClear;
  check(ctrl.submit(probe), "startup clear probe accepted");

  std::uint64_t t = 100;
  for (int i = 0; i < 40 && !ctrl.layout().output_enabled && !ctrl.failed();
       ++i) {
    ctrl.tick(t);
    t += 50;
  }
  check(!ctrl.failed() && ctrl.layout().output_enabled,
        "startup clear probe discovers 82/00 and enables layout output");
  check(!ctrl.drawn(), "startup clear probe does not draw on HUD");

  // Once layout is ready, a guidance frame draws immediately.
  check(ctrl.submit(sample_frame()), "guidance frame accepted after probe");
  for (int i = 0; i < 40 && !ctrl.drawn() && !ctrl.failed(); ++i) {
    ctrl.tick(t);
    t += 50;
  }
  check(!ctrl.failed() && ctrl.drawn(),
        "guidance draws after startup probe enables layout");
}

void test_standby_keepalive_miss_recovers_on_wakeup() {
  FakeVmostTransport transport;
  transport.include_kombi = false;
  entryevo::F54MostController ctrl(transport);

  check(ctrl.submit(sample_frame()), "initial frame submitted");
  std::uint64_t t = 100;
  for (int i = 0; i < 60 && !ctrl.drawn() && !ctrl.failed(); ++i) {
    ctrl.tick(t);
    t += 50;
  }
  check(!ctrl.failed() && ctrl.drawn(), "initial HUD draw succeeds");

  // Simulate driver leaving car without ending navigation: HUD powers down and
  // stops ACKing keepalives. Controller must NOT fail permanently.
  transport.answer_draws = false;
  for (int i = 0; i < 6; ++i) {
    t += 12500;
    ctrl.tick(t);
    t += 1600;
    ctrl.tick(t);
  }
  check(!ctrl.failed(), "controller survives HUD standby without failing");
  check(!ctrl.drawn(), "drawn flag resets after keepalive misses so wake-up redraws");

  // Car wakes up and CarPlay reconnects with the same maneuver.
  transport.answer_draws = true;
  check(ctrl.submit(sample_frame()), "post-wakeup frame submitted");
  for (int i = 0; i < 40 && !ctrl.drawn() && !ctrl.failed(); ++i) {
    ctrl.tick(t);
    t += 50;
  }
  check(!ctrl.failed() && ctrl.drawn(), "HUD redraws cleanly after wake-up");
}

}  // namespace

int main() {
  test_packetizer_dual_terminal();
  test_fallback_when_c04_unanswered();
  test_startup_clear_probe_enables_layout();
  test_standby_keepalive_miss_recovers_on_wakeup();
  if (failures != 0) {
    std::fprintf(stderr, "%d F54 MOST controller tests failed\n", failures);
    return 1;
  }
  std::printf("All F54 MOST controller tests passed\n");
  return 0;
}
