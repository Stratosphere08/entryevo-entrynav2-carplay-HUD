#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "guidance_candidate.h"

extern "C" {
#include "iap2_rgd.h"
}

namespace {

using Bytes = std::vector<std::uint8_t>;
using entryevo::CandidateIdentifyResult;
using entryevo::F54DisplayFrame;
using entryevo::F54FrameKind;
using entryevo::F54FrameSink;
using entryevo::F54HandleMap;
using entryevo::GuidanceCandidate;
using entryevo::GuidanceCandidateMode;
using entryevo::NativeByteArray;
using entryevo::NativeSessionManager;
using entryevo::NativeStartCallLease;
using entryevo::NativeSubscriptionEvent;
using entryevo::NativeSubscriptionOutcome;
using entryevo::NmeArrayAllocator;
using entryevo::NmeArrayOwnershipAdapter;
using entryevo::NmeArrayReplaceStatus;
using entryevo::RgdAdapterStatus;
using entryevo::SessionToken;

const std::uint16_t kComponent = 0x0f0e;
int failures = 0;

void check(bool condition, const std::string& name) {
  if (!condition) {
    ++failures;
    std::cerr << "FAIL: " << name << '\n';
  }
}

std::uint16_t be16(const std::uint8_t* p) {
  return static_cast<std::uint16_t>((static_cast<std::uint16_t>(p[0]) << 8U) | p[1]);
}

void put16(std::uint8_t* p, std::uint16_t value) {
  p[0] = static_cast<std::uint8_t>(value >> 8U);
  p[1] = static_cast<std::uint8_t>(value & 0xffU);
}

struct Signal {
  template <typename Predicate>
  bool wait(Predicate predicate) {
    std::unique_lock<std::mutex> lock(mutex);
    return changed.wait_for(lock, std::chrono::seconds(3), predicate);
  }

  void set(bool* value) {
    {
      std::lock_guard<std::mutex> lock(mutex);
      *value = true;
    }
    changed.notify_all();
  }

  std::mutex mutex;
  std::condition_variable changed;
};

struct FakeNative {
  int start(void* iap, std::uint16_t component) {
    {
      std::lock_guard<std::mutex> lock(mutex);
      ++start_calls;
      started.push_back(iap);
      if (component != kComponent) bad_component = true;
    }
    if (block_start) {
      signal.set(&start_entered);
      signal.wait([this] { return allow_start_return; });
    }
    return start_result;
  }

  void release(void* iap) {
    std::lock_guard<std::mutex> lock(mutex);
    released.push_back(iap);
  }

  int calls() {
    std::lock_guard<std::mutex> lock(mutex);
    return start_calls;
  }

  std::vector<void*> released_copy() {
    std::lock_guard<std::mutex> lock(mutex);
    return released;
  }

  std::mutex mutex;
  int start_calls = 0;
  int start_result = -7;
  bool bad_component = false;
  bool block_start = false;
  bool start_entered = false;
  bool allow_start_return = false;
  std::vector<void*> started;
  std::vector<void*> released;
  Signal signal;
};

struct FakeArena {
  static void* allocate(void* context, std::size_t size) {
    FakeArena& self = *static_cast<FakeArena*>(context);
    ++self.allocations;
    if (self.fail_allocation) return nullptr;
    void* result = std::malloc(size);
    if (result != nullptr) self.live[result] = size;
    return result;
  }

  static void deallocate(void* context, void* allocation) {
    FakeArena& self = *static_cast<FakeArena*>(context);
    ++self.deallocations;
    std::map<void*, std::size_t>::iterator found = self.live.find(allocation);
    if (found == self.live.end()) {
      self.bad_free_seen = true;
      return;
    }
    self.live.erase(found);
    std::free(allocation);
  }

  NmeArrayAllocator allocator() {
    NmeArrayAllocator result;
    result.context = this;
    result.allocate = allocate;
    result.deallocate = deallocate;
    return result;
  }

  std::map<void*, std::size_t> live;
  std::size_t allocations = 0;
  std::size_t deallocations = 0;
  bool fail_allocation = false;
  bool bad_free_seen = false;
};

Bytes stockIdentify() {
  const char name[] = "SyntheticCarPlay";
  std::array<std::uint8_t, 64> payload{};
  const int payload_size = iap2_tlv(payload.data(), payload.size(), 0x0001,
                                    name, sizeof(name));
  std::array<std::uint8_t, 64> frame{};
  const int frame_size = iap2_build_frame(
      frame.data(), frame.size(), 0x1d01, payload.data(),
      static_cast<std::size_t>(payload_size));
  check(payload_size > 0 && frame_size > 0, "Identify fixture builds");
  return Bytes(frame.begin(), frame.begin() + frame_size);
}

NativeByteArray makeArray(FakeArena& arena, const Bytes& source) {
  NativeByteArray result;
  result.data = static_cast<std::uint8_t*>(
      FakeArena::allocate(&arena, source.size()));
  if (result.data != nullptr) {
    std::memcpy(result.data, source.data(), source.size());
    result.count = static_cast<std::int32_t>(source.size());
    result.capacity = static_cast<std::uint32_t>(source.size());
    result.growth = 64;
  }
  return result;
}

Bytes arrayBytes(const NativeByteArray& array) {
  if (array.data == nullptr || array.count <= 0) return Bytes();
  return Bytes(array.data, array.data + array.count);
}

class RecordingSink : public F54FrameSink {
 public:
  bool emit(const F54DisplayFrame& frame) override {
    ++attempts;
    if (!accept) return false;
    frames.push_back(frame);
    return true;
  }

  bool accept = true;
  std::size_t attempts = 0;
  std::vector<F54DisplayFrame> frames;
};

struct Fixture {
  explicit Fixture(GuidanceCandidateMode mode, bool create = true)
      : manager(
            [this](void* iap, std::uint16_t component) {
              return native.start(iap, component);
            },
            [this](void* iap) { native.release(iap); }),
        identify(arena.allocator()),
        array(makeArray(arena, stockIdentify())),
        candidate(manager, identify, sink, kComponent, mode) {
    if (create) {
      void* iap = nullptr;
      const int status = candidate.create_iap(&iap, [](void** out) {
        *out = reinterpret_cast<void*>(0x1000);
        return 0;
      });
      check(status == 0 && iap != nullptr, "fixture native IAP created");
      native_iap = iap;
    }
  }

  ~Fixture() {
    if (array.data != nullptr) FakeArena::deallocate(&arena, array.data);
    array = NativeByteArray{};
    check(!arena.bad_free_seen, "fixture array ownership remains balanced");
  }

  FakeArena arena;
  FakeNative native;
  NativeSessionManager manager;
  NmeArrayOwnershipAdapter identify;
  RecordingSink sink;
  NativeByteArray array;
  GuidanceCandidate candidate;
  void* native_iap = nullptr;
};

struct Payload {
  std::array<std::uint8_t, 2048> bytes{};
  std::size_t length = 0;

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
};

Payload maneuver(std::uint16_t index, std::uint8_t type,
                 const std::string& description, const std::string& road) {
  Payload p;
  p.u16(0x0001, index);
  p.text(0x0002, description);
  p.u8(0x0003, type);
  p.text(0x0004, road);
  p.u32(0x0005, 500);
  p.u8(0x0007, 2);
  p.u8(0x0008, 0);
  return p;
}

Payload update(std::uint8_t route, const std::string& road,
               std::uint32_t distance, std::uint16_t current) {
  Payload p;
  p.u8(0x0001, route);
  p.text(0x0003, road);
  p.u32(0x000a, distance);
  p.u8(0x000c, 2);
  p.u16(0x000d, current);
  return p;
}

Payload routeEnd() {
  Payload p;
  p.u8(0x0001, 0);
  return p;
}

Bytes message(std::uint16_t id, const Payload& payload) {
  Bytes result(6 + payload.length);
  result[0] = 0x40;
  result[1] = 0x40;
  put16(result.data() + 2, static_cast<std::uint16_t>(result.size()));
  put16(result.data() + 4, id);
  if (payload.length != 0) {
    std::memcpy(result.data() + 6, payload.bytes.data(), payload.length);
  }
  return result;
}

Bytes emptyMessage(std::uint16_t id) { return message(id, Payload());}

entryevo::CandidateDecodeResult decode(Fixture& f, const Bytes& bytes,
                                       std::uint64_t now = 100) {
  return f.candidate.incoming_message(bytes.data(), bytes.size(), now);
}

CandidateIdentifyResult ready(Fixture& f) {
  CandidateIdentifyResult identified = f.candidate.outgoing_identify(&f.array);
  check(identified.native_session.valid() && identified.guidance_session.valid(),
        "ready fixture has native and guidance generations");
  check(decode(f, emptyMessage(0x1d02)).guidance.applied(),
        "Identify acceptance applied");
  check(decode(f, emptyMessage(0xaa05)).guidance.applied(),
        "authentication success applied");
  return identified;
}

void drawSyntheticRoute(Fixture& f, bool expect_applied = true) {
  const Payload next = maneuver(4, 1, "Turn left", "Next Road");
  const Payload current = maneuver(3, 2, "Turn right", "Target Road");
  const Payload live = update(1, "中央大街", 40, 3);
  const RgdAdapterStatus expected =
      expect_applied ? RgdAdapterStatus::kApplied : RgdAdapterStatus::kIgnored;
  check(decode(f, message(0x5202, next), 100).guidance.status == expected,
        "next maneuver follows candidate mode");
  check(decode(f, message(0x5202, current), 101).guidance.status == expected,
        "current maneuver follows candidate mode");
  check(decode(f, message(0x5201, live), 110).guidance.status == expected,
        "current guidance update follows candidate mode");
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

void enableMiniLayout(Fixture& f) {
  f.candidate.set_layout(entryevo::identify_f54_layout(miniHandles()));
}

void observeOnlyIsCompletelyPassive() {
  Fixture f(GuidanceCandidateMode::kObserveOnly);
  const Bytes before = arrayBytes(f.array);
  const std::size_t allocations = f.arena.allocations;
  const CandidateIdentifyResult identified = f.candidate.outgoing_identify(&f.array);
  check(identified.native_session.valid() &&
            identified.replacement.status == NmeArrayReplaceStatus::kAlreadyDeclared &&
            !identified.declaration_ready && arrayBytes(f.array) == before &&
            f.arena.allocations == allocations && f.arena.deallocations == 0,
        "observe-only leaves Identify bytes and allocator untouched");
  ready(f);
  drawSyntheticRoute(f, false);
  const NativeSubscriptionOutcome tick = f.candidate.subscription_tick(1000);
  check(tick.event == NativeSubscriptionEvent::kRejected && f.native.calls() == 0 &&
            f.sink.frames.empty() && !f.candidate.start_worker(),
        "observe-only never Starts, emits or launches a worker");
}

void declareOnlyRebuildsButDoesNotStartOrReceive() {
  Fixture f(GuidanceCandidateMode::kDeclareOnly);
  const CandidateIdentifyResult identified = ready(f);
  check(identified.declaration_ready &&
            identified.replacement.status == NmeArrayReplaceStatus::kReplaced &&
            be16(f.array.data + 4) == 0x1d01,
        "declare-only performs strict Identify replacement");
  drawSyntheticRoute(f, false);
  check(f.candidate.subscription_tick(1000).event ==
            NativeSubscriptionEvent::kRejected &&
            f.native.calls() == 0 && f.sink.frames.empty() &&
            !f.candidate.start_worker(),
        "declare-only blocks Start, RGD display and worker");
}

void receiveOnlyStartsOnceAndParsesWithoutHud() {
  Fixture f(GuidanceCandidateMode::kReceiveOnly);
  enableMiniLayout(f);
  ready(f);
  const NativeSubscriptionOutcome started = f.candidate.subscription_tick(1000);
  check(started.event == NativeSubscriptionEvent::kCallReturned &&
            started.native_called && started.native_result == -7 &&
            f.native.calls() == 1 && !f.native.bad_component,
        "receive-only preserves native Start result and component");
  drawSyntheticRoute(f);
  check(f.native.calls() == 1 && f.sink.frames.empty() &&
            f.candidate.subscription_tick(2000).event ==
                NativeSubscriptionEvent::kWaiting,
        "receive-only parses guidance without HUD or duplicate Start");
}

void hudCandidateBuildsExpectedAbstractF54Frames() {
  Fixture f(GuidanceCandidateMode::kHudOutput);
  enableMiniLayout(f);
  ready(f);
  drawSyntheticRoute(f);
  check(f.sink.frames.size() == 1, "HUD candidate emits one abstract guidance frame");
  const F54DisplayFrame& frame = f.sink.frames.back();
  check(frame.kind == F54FrameKind::kGuidance && frame.terminal == 0x82 &&
            frame.guidance.road == "Target Road" && frame.guidance.distance_m == 40 &&
            frame.guidance.distance_text == "40" &&
            frame.guidance.display_distance_unit == 1 &&
            frame.guidance.maneuver_index == 3 && frame.guidance.maneuver_type == 8 &&
            frame.guidance.has_next_maneuver && frame.guidance.next_maneuver_type == 7,
        "HUD frame prefers upcoming road metric distance turn and next turn");

  f.sink.accept = false;
  const std::size_t attempts = f.sink.attempts;
  const auto failed_clear = decode(f, message(0x5201, routeEnd()), 120);
  check(failed_clear.guidance.applied() && !failed_clear.output_accepted &&
            f.sink.frames.size() == 1 && f.sink.attempts == attempts + 1,
        "route-end sink failure is reported without losing owned output");
  f.sink.accept = true;
  const auto retried_clear = decode(f, message(0x5201, routeEnd()), 121);
  check(retried_clear.output_accepted && f.sink.frames.size() == 2 &&
            f.sink.frames.back().kind == F54FrameKind::kClear,
        "route-end clear can be retried after transport failure");
}

void oemPriorityAndLayoutGateRemainFailClosed() {
  Fixture f(GuidanceCandidateMode::kHudOutput);
  ready(f);
  drawSyntheticRoute(f);
  check(f.sink.frames.empty(), "missing validated F54 layout emits nothing");

  enableMiniLayout(f);
  const Payload live = update(1, "中央大街", 40, 3);
  check(decode(f, message(0x5201, live), 111).output_accepted &&
            f.sink.frames.size() == 1,
        "validated layout enables subsequent update");

  f.candidate.set_oem_navigation_active(true);
  check(f.sink.frames.size() == 2 &&
            f.sink.frames.back().kind == F54FrameKind::kClear &&
            !decode(f, message(0x5201, live), 112).output_accepted &&
            f.sink.frames.size() == 2,
        "OEM navigation clears and suppresses CarPlay output");
  f.candidate.set_oem_navigation_active(false);
  check(decode(f, message(0x5201, live), 113).output_accepted &&
            f.sink.frames.size() == 3,
        "CarPlay output resumes only after OEM priority is released");
}

void identifyRejectionEndsAndReleasesSession() {
  Fixture f(GuidanceCandidateMode::kHudOutput);
  enableMiniLayout(f);
  ready(f);
  drawSyntheticRoute(f);
  const auto rejected = decode(f, emptyMessage(0x1d03), 120);
  check(rejected.recognized && rejected.guidance.applied() &&
            !f.manager.snapshot().current.valid() &&
            f.native.released_copy() == std::vector<void*>{f.native_iap} &&
            f.sink.frames.size() == 2 &&
            f.sink.frames.back().kind == F54FrameKind::kClear,
        "Identify rejection clears output and releases current native object");
  const Bytes before = arrayBytes(f.array);
  const CandidateIdentifyResult after = f.candidate.outgoing_identify(&f.array);
  check(!after.native_session.valid() && !after.guidance_session.valid() &&
            after.replacement.status == NmeArrayReplaceStatus::kRejected &&
            arrayBytes(f.array) == before &&
            f.candidate.subscription_tick(1000).event ==
                NativeSubscriptionEvent::kWaiting &&
            f.native.calls() == 0,
        "rejected session cannot redeclare or Start without a new IAP");
}

void creationAndAllocationFailuresLeaveSourceUntouched() {
  Fixture f(GuidanceCandidateMode::kReceiveOnly, false);
  int create_calls = 0;
  check(f.candidate.create_iap(nullptr, [&create_calls](void**) {
          ++create_calls;
          return 0;
        }) == 11 && create_calls == 0,
        "null native output is rejected before native Create");

  void* out = reinterpret_cast<void*>(0x2222);
  check(f.candidate.create_iap(&out, [&create_calls](void** value) {
          ++create_calls;
          *value = reinterpret_cast<void*>(0x2222);
          return 19;
        }) == 19 && create_calls == 1 && !f.manager.snapshot().current.valid(),
        "failed native Create never registers an object");
  const Bytes before = arrayBytes(f.array);
  const CandidateIdentifyResult no_iap = f.candidate.outgoing_identify(&f.array);
  check(!no_iap.native_session.valid() && !no_iap.guidance_session.valid() &&
            no_iap.replacement.status == NmeArrayReplaceStatus::kRejected &&
            arrayBytes(f.array) == before,
        "Identify without a live IAP fails closed");

  check(f.candidate.create_iap(&out, [](void** value) {
          *value = reinterpret_cast<void*>(0x3000);
          return 0;
        }) == 0 && f.manager.snapshot().current.valid(),
        "valid native Create succeeds after earlier failures");
  f.arena.fail_allocation = true;
  const CandidateIdentifyResult allocation = f.candidate.outgoing_identify(&f.array);
  check(allocation.replacement.status == NmeArrayReplaceStatus::kRejected &&
            !allocation.declaration_ready && arrayBytes(f.array) == before &&
            f.arena.live.count(f.array.data) == 1 && !f.arena.bad_free_seen,
        "allocation failure preserves original Identify allocation");
  check(f.candidate.subscription_tick(1000).event ==
            NativeSubscriptionEvent::kWaiting && f.native.calls() == 0,
        "undeclared session never reaches native Start");
}

void repeatedIdentifyKeepsSameIapAndInvalidatesOldLease() {
  Fixture f(GuidanceCandidateMode::kHudOutput);
  enableMiniLayout(f);
  const CandidateIdentifyResult first = ready(f);
  drawSyntheticRoute(f);
  std::unique_ptr<NativeStartCallLease> old_lease = f.manager.acquire_start_lease();
  check(old_lease && old_lease->can_subscribe(), "old ready lease acquired");

  const CandidateIdentifyResult second = f.candidate.outgoing_identify(&f.array);
  check(second.native_session.valid() && second.native_session != first.native_session &&
            second.replacement.status == NmeArrayReplaceStatus::kAlreadyDeclared &&
            second.declaration_ready && f.native.released_copy().empty() &&
            !old_lease->can_subscribe() && old_lease->start_route_guidance(kComponent) == 11 &&
            !f.manager.end(first.native_session),
        "repeated Identify changes generation without releasing the live IAP");
  check(f.sink.frames.size() == 2 &&
            f.sink.frames.back().kind == F54FrameKind::kClear,
        "repeated Identify clears only the prior guidance generation");
  old_lease.reset();
  check(f.native.released_copy().empty(),
        "dropping stale generation lease does not release current IAP");

  ready(f);
  drawSyntheticRoute(f);
  void* replacement = nullptr;
  check(f.candidate.create_iap(&replacement, [](void** out) {
          *out = reinterpret_cast<void*>(0x4000);
          return 0;
        }) == 0 && replacement != f.native_iap &&
            f.native.released_copy() == std::vector<void*>{f.native_iap} &&
            f.sink.frames.back().kind == F54FrameKind::kClear,
        "actual IAP replacement clears guidance and releases old object once");
}

void malformedAndOutOfScopeMessagesNeverEmit() {
  Fixture f(GuidanceCandidateMode::kHudOutput);
  enableMiniLayout(f);
  ready(f);
  const Bytes valid = message(0x5201, update(1, "Central", 40, 3));
  for (std::size_t size = 0; size < valid.size(); ++size) {
    const auto result = f.candidate.incoming_message(valid.data(), size, 100);
    check(!result.output_accepted, "truncated session message never emits");
  }
  Bytes wrong_magic = valid;
  wrong_magic[0] = 0x41;
  check(decode(f, wrong_magic).guidance.status == RgdAdapterStatus::kRejected,
        "wrong session magic rejected");
  Bytes wrong_length = valid;
  put16(wrong_length.data() + 2, static_cast<std::uint16_t>(wrong_length.size() + 1));
  check(decode(f, wrong_length).guidance.status == RgdAdapterStatus::kRejected,
        "non-exact session length rejected");
  check(f.candidate.incoming_message(nullptr, 0, 100).guidance.status ==
            RgdAdapterStatus::kRejected,
        "null session body rejected");

  const auto lanes = decode(f, emptyMessage(0x5204));
  const auto unrelated = decode(f, emptyMessage(0x1234));
  check(lanes.recognized && lanes.guidance.status == RgdAdapterStatus::kRejected &&
            !unrelated.recognized &&
            unrelated.guidance.status == RgdAdapterStatus::kIgnored &&
            f.sink.frames.empty(),
        "empty lane guidance rejected and unrelated messages ignored");
}

void stopWaitsForInflightStartAndPreventsAllNewWork() {
  Fixture f(GuidanceCandidateMode::kReceiveOnly);
  ready(f);
  f.native.block_start = true;
  check(f.candidate.start_worker(), "receive worker starts");
  check(f.native.signal.wait([&f] { return f.native.start_entered; }),
        "worker entered blocked native Start");

  std::atomic<bool> stopped{false};
  std::thread stopper([&] {
    f.candidate.stop();
    stopped = true;
  });
  std::this_thread::sleep_for(std::chrono::milliseconds(30));
  check(!stopped.load() && f.native.released_copy().empty(),
        "stop waits for inflight Start and defers native release");
  f.native.signal.set(&f.native.allow_start_return);
  stopper.join();

  const int calls = f.native.calls();
  const NativeSubscriptionOutcome after_stop = f.candidate.subscription_tick(5000);
  check(stopped.load() && !f.candidate.worker_running() &&
            f.native.released_copy() == std::vector<void*>{f.native_iap} &&
            !f.candidate.start_worker() && !after_stop.native_called &&
            (after_stop.event == NativeSubscriptionEvent::kWaiting ||
             after_stop.event == NativeSubscriptionEvent::kBackoff) &&
            f.native.calls() == calls,
        "stopped candidate cannot restart worker or acquire another Start lease");
  const Bytes before = arrayBytes(f.array);
  check(!f.candidate.outgoing_identify(&f.array).native_session.valid() &&
            arrayBytes(f.array) == before &&
            f.candidate.create_iap(&f.native_iap, [](void** out) {
              *out = reinterpret_cast<void*>(0x5000);
              return 0;
            }) == 11 && f.native.calls() == calls,
        "stopped candidate rejects Identify and native Create without side effects");
}

}  // namespace

int main() {
  observeOnlyIsCompletelyPassive();
  declareOnlyRebuildsButDoesNotStartOrReceive();
  receiveOnlyStartsOnceAndParsesWithoutHud();
  hudCandidateBuildsExpectedAbstractF54Frames();
  oemPriorityAndLayoutGateRemainFailClosed();
  identifyRejectionEndsAndReleasesSession();
  creationAndAllocationFailuresLeaveSourceUntouched();
  repeatedIdentifyKeepsSameIapAndInvalidatesOldLease();
  malformedAndOutOfScopeMessagesNeverEmit();
  stopWaitsForInflightStartAndPreventsAllNewWork();
  if (failures != 0) {
    std::cerr << failures << " guidance candidate test(s) failed\n";
    return EXIT_FAILURE;
  }
  std::cout << "All minimal guidance candidate tests passed\n";
  return EXIT_SUCCESS;
}
