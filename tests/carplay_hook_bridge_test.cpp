#include <array>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <map>
#include <string>
#include <thread>
#include <vector>

#include "carplay_hook_bridge.h"

extern "C" {
#include "iap2_rgd.h"
}

namespace {

int failures = 0;
void check(bool condition, const std::string& name) {
  if (!condition) {
    ++failures;
    std::cerr << "FAIL: " << name << '\n';
  }
}

struct Arena {
  std::map<void*, std::size_t> live;
  std::map<std::uint32_t, std::uint8_t*> decode_map;
  std::map<std::uint8_t*, std::uint32_t> encode_map;
  std::uint32_t next = 0x20000;

  static void* allocate(void* context, std::size_t size) {
    Arena& self = *static_cast<Arena*>(context);
    std::uint8_t* p = static_cast<std::uint8_t*>(std::malloc(size));
    if (p == nullptr) return nullptr;
    self.live[p] = size;
    self.decode_map[self.next] = p;
    self.encode_map[p] = self.next;
    self.next += 0x1000;
    return p;
  }
  static void deallocate(void* context, void* p) {
    Arena& self = *static_cast<Arena*>(context);
    check(self.live.erase(p) == 1, "bridge native free is unique");
    std::free(p);
  }
  static std::uint8_t* decode(void* context, std::uint32_t address) {
    Arena& self = *static_cast<Arena*>(context);
    return self.decode_map[address];
  }
  static std::uint32_t encode(void* context, std::uint8_t* p) {
    Arena& self = *static_cast<Arena*>(context);
    return self.encode_map[p];
  }
  entryevo::NmeArrayAllocator allocator() {
    entryevo::NmeArrayAllocator a;
    a.context = this;
    a.allocate = allocate;
    a.deallocate = deallocate;
    return a;
  }
  entryevo::CarPlayPointerCodec codec() {
    entryevo::CarPlayPointerCodec c;
    c.context = this;
    c.decode = decode;
    c.encode = encode;
    return c;
  }
};

struct Sink : entryevo::F54FrameSink {
  bool emit(const entryevo::F54DisplayFrame&) override { return false; }
};

int starts = 0;
std::uint16_t started_id = 0;
int nativeStart(void*, std::uint32_t count, const std::uint16_t* ids) {
  if (count == 1 && ids != nullptr) {
    ++starts;
    started_id = ids[0];
  }
  return 0;
}

std::vector<std::uint8_t> identify() {
  const char name[] = "SyntheticCarPlay";
  std::array<std::uint8_t, 64> payload{};
  const int pn = iap2_tlv(payload.data(), payload.size(), 1, name, sizeof(name));
  std::array<std::uint8_t, 64> body{};
  const int n = iap2_build_frame(body.data(), body.size(), 0x1d01,
                                 payload.data(), static_cast<std::size_t>(pn));
  return std::vector<std::uint8_t>(body.begin(), body.begin() + n);
}

struct Raw {
  std::array<std::uint8_t, 16> bytes{};
  std::uint32_t address() const {
    std::uint32_t p;
    std::memcpy(&p, bytes.data(), 4);
    return p;
  }
};

Raw makeRaw(Arena& arena, const std::vector<std::uint8_t>& source) {
  void* p = Arena::allocate(&arena, source.size());
  std::memcpy(p, source.data(), source.size());
  Raw raw;
  const std::int32_t count = static_cast<std::int32_t>(source.size());
  const std::uint32_t capacity = static_cast<std::uint32_t>(source.size());
  const std::uint32_t growth = 64;
  const std::uint32_t address = Arena::encode(&arena,
                                               static_cast<std::uint8_t*>(p));
  std::memcpy(raw.bytes.data(), &address, 4);
  std::memcpy(raw.bytes.data() + 4, &count, 4);
  std::memcpy(raw.bytes.data() + 8, &capacity, 4);
  std::memcpy(raw.bytes.data() + 12, &growth, 4);
  return raw;
}

void releaseRaw(Arena& arena, const Raw& raw) {
  void* p = Arena::decode(&arena, raw.address());
  if (p != nullptr) Arena::deallocate(&arena, p);
}

void lateChannelDoesNotBlockDeclarationButGatesStart() {
  Arena arena;
  Sink sink;
  std::atomic<bool> channel_live(false);
  entryevo::CarPlayHookBridge bridge(
      sink, arena.allocator(), 0x0f0e,
      entryevo::GuidanceCandidateMode::kReceiveOnly, arena.codec(),
      [&channel_live](void*) { return channel_live.load(); });
  std::array<void*, 68> vtable{};
  vtable[67] = reinterpret_cast<void*>(&nativeStart);
  void* iap[1] = {vtable.data()};
  void* created = iap;
  check(bridge.adopt_created_iap(&created, 0, false) == 0 &&
            !bridge.worker_running(),
        "proxy IAP is passed through without registration or worker");
  Raw raw = makeRaw(arena, identify());
  const Raw original = raw;
  check(bridge.outgoing_identify(raw.bytes.data()).replacement.status ==
            entryevo::NmeArrayReplaceStatus::kRejected &&
            raw.bytes == original.bytes,
        "Identify without real IAP is unchanged");
  check(bridge.adopt_created_iap(&created, 0, true) == 0 &&
            bridge.worker_running(),
        "concrete IAP is registered before its channel becomes ready");
  check(bridge.outgoing_identify(raw.bytes.data()).declaration_ready,
        "late channel does not block the Identify declaration");
  const std::uint8_t accepted[] = {0x40, 0x40, 0, 6, 0x1d, 0x02};
  const std::uint8_t authenticated[] = {0x40, 0x40, 0, 6, 0xaa, 0x05};
  bridge.incoming_message(accepted, sizeof(accepted), 1000);
  bridge.incoming_message(authenticated, sizeof(authenticated), 1001);
  std::this_thread::sleep_for(std::chrono::milliseconds(350));
  check(starts == 0, "native Start remains blocked while channel is offline");
  channel_live = true;
  for (int i = 0; i < 40 && starts == 0; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
  }
  check(starts == 1 && started_id == 0x0f0e,
        "worker starts only after the late channel becomes ready");
  void* proxy = iap;
  check(bridge.adopt_created_iap(&proxy, 0, false) == 0 &&
            bridge.worker_running(),
        "later proxy cannot displace real session");
  bridge.stop();
  check(!bridge.worker_running(), "bridge stop joins receive worker");
  releaseRaw(arena, raw);
  check(arena.live.empty(), "all fake native arrays released");
}

void observeModeIsPassive() {
  Arena arena;
  Sink sink;
  entryevo::CarPlayHookBridge bridge(
      sink, arena.allocator(), 0x0f0e,
      entryevo::GuidanceCandidateMode::kObserveOnly, arena.codec());
  std::array<void*, 68> vtable{};
  vtable[67] = reinterpret_cast<void*>(&nativeStart);
  void* iap[1] = {vtable.data()};
  void* created = iap;
  bridge.adopt_created_iap(&created, 0, true);
  Raw raw = makeRaw(arena, identify());
  const Raw before = raw;
  const entryevo::CandidateIdentifyResult result =
      bridge.outgoing_identify(raw.bytes.data());
  check(result.replacement.status ==
            entryevo::NmeArrayReplaceStatus::kAlreadyDeclared &&
            raw.bytes == before.bytes && !bridge.worker_running(),
        "default observation neither patches nor subscribes");
  bridge.stop();
  releaseRaw(arena, raw);
}

}  // namespace

int main() {
  lateChannelDoesNotBlockDeclarationButGatesStart();
  observeModeIsPassive();
  if (failures != 0) return 1;
  std::cout << "PASS CarPlay hook bridge and concrete IAP filtering\n";
  return 0;
}
