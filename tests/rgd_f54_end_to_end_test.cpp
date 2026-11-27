#include <array>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

#include "f54_hud.h"
#include "rgd_guidance_adapter.h"

extern "C" {
#include "iap2_rgd.h"
}

namespace {

using entryevo::F54DisplayFrame;
using entryevo::F54FrameKind;
using entryevo::F54FrameSink;
using entryevo::F54GuidanceOutput;
using entryevo::F54HandleMap;
using entryevo::RgdAdapterStatus;
using entryevo::RgdGuidanceAdapter;
using entryevo::SessionToken;

int failures = 0;

void check(bool condition, const char* name) {
  if (!condition) {
    ++failures;
    std::cerr << "FAIL: " << name << '\n';
  }
}

struct Payload {
  std::array<std::uint8_t, 2048> bytes{};
  std::size_t length = 0;

  const std::uint8_t* data() const { return bytes.data(); }
  std::size_t size() const { return length; }

  bool tlv(std::uint16_t id, const void* value, std::size_t value_size) {
    const int written = iap2_tlv(bytes.data() + length, bytes.size() - length,
                                 id, value, value_size);
    if (written <= 0) return false;
    length += static_cast<std::size_t>(written);
    return true;
  }
  bool u8(std::uint16_t id, std::uint8_t value) { return tlv(id, &value, 1); }
  bool u16(std::uint16_t id, std::uint16_t value) {
    std::uint8_t data[2];
    wbe16(data, value);
    return tlv(id, data, sizeof(data));
  }
  bool u32(std::uint16_t id, std::uint32_t value) {
    std::uint8_t data[4];
    wbe32(data, value);
    return tlv(id, data, sizeof(data));
  }
  bool text(std::uint16_t id, const std::string& value) {
    return tlv(id, value.c_str(), value.size() + 1);
  }
  void raw(std::uint8_t value) { bytes[length++] = value; }
};

Payload maneuver(std::uint16_t index, std::uint8_t type,
                 const std::string& description, const std::string& road,
                 std::uint8_t side = 0) {
  Payload p;
  p.u16(0x0001, index);
  p.text(0x0002, description);
  p.u8(0x0003, type);
  p.text(0x0004, road);
  p.u32(0x0005, 500);
  p.u8(0x0007, 2);
  p.u8(0x0008, side);
  return p;
}

Payload update(std::uint8_t route, const std::string& road,
               std::uint32_t distance, std::uint8_t units,
               std::uint16_t current) {
  Payload p;
  p.u8(0x0001, route);
  p.text(0x0003, road);
  p.u32(0x000a, distance);
  p.u8(0x000c, units);
  p.u16(0x000d, current);
  return p;
}

Payload routeEnd() {
  Payload p;
  p.u8(0x0001, 0);
  return p;
}

F54HandleMap miniHandles() {
  F54HandleMap handles;
  handles.frame = 1;
  handles.street = 2;
  handles.distance = 3;
  handles.unit = 4;
  handles.picture_a = 5;
  return handles;
}

class RecordingSink : public F54FrameSink {
 public:
  bool emit(const F54DisplayFrame& frame) override {
    frames.push_back(frame);
    return true;
  }
  std::vector<F54DisplayFrame> frames;
};

SessionToken ready(RgdGuidanceAdapter* adapter) {
  const SessionToken token = adapter->begin_identify();
  adapter->session().mark_declaration_patched(token);
  adapter->session().mark_identify_accepted(token);
  adapter->session().mark_authentication_succeeded(token);
  return token;
}

struct Fixture {
  Fixture() : output(sink) {
    token = ready(&adapter);
    output.set_layout(entryevo::identify_f54_layout(miniHandles()));
  }

  RgdGuidanceAdapter adapter;
  RecordingSink sink;
  F54GuidanceOutput output;
  SessionToken token;
};

void completeSyntheticRouteReachesF54Frame() {
  Fixture f;
  const Payload next = maneuver(4, 1, "Turn left", "Next Road");
  const Payload current = maneuver(3, 2, "Turn right", "Target Road");
  check(f.adapter.handle_maneuver(f.token, next.data(), next.size(), 100).applied(),
        "future maneuver cached");
  check(f.adapter.handle_maneuver(f.token, current.data(), current.size(), 101).applied(),
        "current maneuver cached");
  check(!f.adapter.view(102).visible,
        "maneuver burst alone does not flicker display");

  const Payload live = update(1, "中央大街", 40, 2, 3);
  const auto result = f.adapter.handle_update(f.token, live.data(), live.size(), 110);
  check(result.applied() && result.reason == "exact current maneuver rendered",
        "0x5201 selects exact current maneuver");
  check(f.output.update(f.token, f.adapter.session(), f.adapter.view(110)),
        "navigation view passes F54 output gate");
  check(f.sink.frames.size() == 1, "one F54 guidance frame emitted");
  const auto& frame = f.sink.frames.back();
  check(frame.kind == F54FrameKind::kGuidance && frame.generation == f.token.generation &&
            frame.guidance.maneuver_index == 3 && frame.guidance.maneuver_type == 8 &&
            frame.guidance.distance_m == 40 && frame.guidance.distance_text == "40" &&
            frame.guidance.display_distance_unit == 1 &&
            frame.guidance.road == "Target Road" &&
            frame.guidance.has_next_maneuver && frame.guidance.next_maneuver_type == 7,
        "frame prefers after-maneuver road name and preserves translated fields");

  // Long straight / expressway (>1 km) sends dist_units=0 (km) in iAP2.
  const Payload kilometres = update(1, "Central", 1250, 0, 3);
  check(f.adapter.handle_update(f.token, kilometres.data(), kilometres.size(), 120).applied(),
        "kilometre unit update (dist_units=0) accepted");
  f.output.update(f.token, f.adapter.session(), f.adapter.view(120));
  check(f.sink.frames.back().guidance.distance_text == "1.2" &&
            f.sink.frames.back().guidance.display_distance_unit == 3,
        "tenths-of-kilometres display mapping retained");

  // Transient loading/hazard popup holds display without breaking recovery.
  Payload loading;
  loading.u8(0x0001, 3);
  check(f.adapter.handle_update(f.token, loading.data(), loading.size(), 125).applied() &&
            f.adapter.view(125).visible,
        "loading/popup state holds last maneuver");

  const Payload ended = routeEnd();
  check(f.adapter.handle_update(f.token, ended.data(), ended.size(), 130).applied(),
        "route end applied");
  check(f.output.update(f.token, f.adapter.session(), f.adapter.view(130)) &&
            f.sink.frames.back().kind == F54FrameKind::kClear,
        "route end clears owned F54 output");

  // If iOS resumes sending 0x5201 after a transient popup/clear without
  // resending 0x5202, cached maneuver lets HUD recover automatically.
  const Payload resumed = update(1, "Central", 30, 2, 3);
  check(f.adapter.handle_update(f.token, resumed.data(), resumed.size(), 140).applied() &&
            f.adapter.view(140).visible,
        "HUD recovers automatically if iOS resumes 0x5201 after transient clear");
}

void reconnectRejectsOldPacketsAndRequiresNewManeuver() {
  Fixture f;
  const Payload current = maneuver(3, 2, "Turn right", "Target Road");
  const Payload live = update(1, "Central", 40, 2, 3);
  f.adapter.handle_maneuver(f.token, current.data(), current.size(), 100);
  f.adapter.handle_update(f.token, live.data(), live.size(), 110);
  f.output.update(f.token, f.adapter.session(), f.adapter.view(110));
  const SessionToken old = f.token;

  f.token = f.adapter.begin_identify();
  check(!f.adapter.view(111).visible, "new Identify clears route model");
  const auto stale = f.adapter.handle_update(old, live.data(), live.size(), 112);
  check(stale.status == RgdAdapterStatus::kIgnored,
        "old-generation 0x5201 ignored");
  check(!f.output.update(old, f.adapter.session(), f.adapter.view(112)),
        "old generation cannot draw after reconnect");
  check(f.output.clear(old), "previous owner can clean up during reconnect");

  f.adapter.session().mark_declaration_patched(f.token);
  f.adapter.session().mark_identify_accepted(f.token);
  f.adapter.session().mark_authentication_succeeded(f.token);
  const auto awaiting = f.adapter.handle_update(f.token, live.data(), live.size(), 120);
  check(awaiting.applied() && awaiting.reason == "awaiting exact current maneuver" &&
            !f.adapter.view(120).visible,
        "new session never falls back to old cached maneuver");
}

void malformedAndUnsupportedInputsDoNotReachDisplay() {
  Fixture f;
  const Payload valid = update(1, "Central", 40, 2, 3);
  {
    Payload p = valid;
    p.raw(0);
    check(f.adapter.handle_update(f.token, p.data(), p.size(), 100).status ==
              RgdAdapterStatus::kRejected,
          "trailing byte rejected before upstream parser");
  }
  {
    Payload p = valid;
    p.u8(0x0001, 1);
    check(f.adapter.handle_update(f.token, p.data(), p.size(), 100).status ==
              RgdAdapterStatus::kRejected,
          "duplicate known TLV rejected");
  }
  {
    const Payload p = update(1, "Central", 40, 9, 3);
    check(f.adapter.handle_update(f.token, p.data(), p.size(), 100).status ==
              RgdAdapterStatus::kRejected,
          "out-of-range iAP2 distance unit rejected");
  }
  {
    Payload p;
    p.u8(0x0001, 1);
    check(f.adapter.handle_update(f.token, p.data(), p.size(), 100).status ==
              RgdAdapterStatus::kRejected,
          "active update without distance/current fields rejected");
  }
  {
    const Payload p = update(1, std::string(128, 'x'), 40, 2, 3);
    check(f.adapter.handle_update(f.token, p.data(), p.size(), 100).status ==
              RgdAdapterStatus::kRejected,
          "text beyond upstream fixed buffer rejected rather than truncated");
  }
  {
    Payload p;
    p.u8(0x0001, 1);
    const std::uint8_t bad[] = {0xc0, 0xaf, 0};
    p.tlv(0x0003, bad, sizeof(bad));
    p.u32(0x000a, 40);
    p.u8(0x000c, 2);
    p.u16(0x000d, 3);
    check(f.adapter.handle_update(f.token, p.data(), p.size(), 100).status ==
              RgdAdapterStatus::kRejected,
          "invalid UTF-8 text rejected");
  }
  {
    Payload p;
    p.u8(0x0001, 1);
    const std::uint8_t bad[] = {'A', 0, 'B'};
    p.tlv(0x0003, bad, sizeof(bad));
    p.u32(0x000a, 40);
    p.u8(0x000c, 2);
    p.u16(0x000d, 3);
    check(f.adapter.handle_update(f.token, p.data(), p.size(), 100).status ==
              RgdAdapterStatus::kRejected,
          "embedded NUL rejected");
  }
  check(f.sink.frames.empty(), "rejected inputs never emit F54 frames");
}

void exactTextBoundaryAndMetricRoundingWork() {
  Fixture f;
  const Payload current = maneuver(3, 2, "Turn right", "Target Road");
  f.adapter.handle_maneuver(f.token, current.data(), current.size(), 100);
  const Payload boundary = update(1, std::string(127, 'x'), 5, 2, 3);
  check(f.adapter.handle_update(f.token, boundary.data(), boundary.size(), 110).applied(),
        "127-byte text plus terminator fits upstream buffer");
  check(f.adapter.view(110).maneuver.distance_text == "10",
        "sub-10-metre display uses minimum 10");

  const Payload rounded = update(1, "Central", 120, 2, 3);
  f.adapter.handle_update(f.token, rounded.data(), rounded.size(), 120);
  check(f.adapter.view(120).maneuver.distance_text == "100",
        "100-to-999-metre display rounds down to 50-metre step");
}

void allTruncatedPrefixesAreMemorySafe() {
  Fixture f;
  const Payload u = update(1, "Central", 40, 2, 3);
  const Payload m = maneuver(3, 2, "Turn right", "Target Road");
  for (std::size_t size = 0; size <= u.size(); ++size) {
    f.adapter.handle_update(f.token, u.data(), size, 100);
  }
  for (std::size_t size = 0; size <= m.size(); ++size) {
    f.adapter.handle_maneuver(f.token, m.data(), size, 100);
  }
  check(f.adapter.handle_update(f.token, u.data(), u.size(), 110).applied(),
        "full update still accepted after prefix sweep");
  check(f.adapter.handle_maneuver(f.token, m.data(), m.size(), 111).applied(),
        "full maneuver still accepted after prefix sweep");
}

}  // namespace

int main() {
  completeSyntheticRouteReachesF54Frame();
  reconnectRejectsOldPacketsAndRequiresNewManeuver();
  malformedAndUnsupportedInputsDoNotReachDisplay();
  exactTextBoundaryAndMetricRoundingWork();
  allTruncatedPrefixesAreMemorySafe();
  if (failures != 0) {
    std::cerr << failures << " RGD/F54 end-to-end test(s) failed\n";
    return EXIT_FAILURE;
  }
  std::cout << "All synthetic RGD to F54 end-to-end tests passed\n";
  return EXIT_SUCCESS;
}
