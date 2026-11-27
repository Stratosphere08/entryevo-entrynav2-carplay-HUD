#include <array>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <map>
#include <string>
#include <vector>

#include "carplay_arm32.h"

extern "C" {
#include "iap2_rgd.h"
}

namespace {

using Bytes = std::vector<std::uint8_t>;
int failures = 0;

void check(bool condition, const std::string& name) {
  if (!condition) {
    ++failures;
    std::cerr << "FAIL: " << name << '\n';
  }
}

struct FakeArm32Arena {
  std::map<void*, std::size_t> live;
  std::map<std::uint32_t, std::uint8_t*> decode_map;
  std::map<std::uint8_t*, std::uint32_t> encode_map;
  std::uint32_t next = 0x10000;
  std::size_t allocations = 0;
  std::size_t deallocations = 0;
  bool fail = false;

  static void* allocate(void* context, std::size_t size) {
    FakeArm32Arena& self = *static_cast<FakeArm32Arena*>(context);
    ++self.allocations;
    if (self.fail) return nullptr;
    std::uint8_t* result = static_cast<std::uint8_t*>(std::malloc(size));
    if (result == nullptr) return nullptr;
    self.live[result] = size;
    self.decode_map[self.next] = result;
    self.encode_map[result] = self.next;
    self.next += 0x1000;
    return result;
  }

  static void deallocate(void* context, void* allocation) {
    FakeArm32Arena& self = *static_cast<FakeArm32Arena*>(context);
    ++self.deallocations;
    std::map<void*, std::size_t>::iterator found = self.live.find(allocation);
    check(found != self.live.end(), "deallocation belongs to native arena");
    if (found == self.live.end()) return;
    self.live.erase(found);
    std::free(allocation);
  }

  static std::uint8_t* decode(void* context, std::uint32_t address) {
    FakeArm32Arena& self = *static_cast<FakeArm32Arena*>(context);
    std::map<std::uint32_t, std::uint8_t*>::iterator found =
        self.decode_map.find(address);
    return found == self.decode_map.end() ? nullptr : found->second;
  }

  static std::uint32_t encode(void* context, std::uint8_t* pointer) {
    FakeArm32Arena& self = *static_cast<FakeArm32Arena*>(context);
    std::map<std::uint8_t*, std::uint32_t>::iterator found =
        self.encode_map.find(pointer);
    return found == self.encode_map.end() ? 0 : found->second;
  }

  entryevo::NmeArrayAllocator allocator() {
    entryevo::NmeArrayAllocator result;
    result.context = this;
    result.allocate = allocate;
    result.deallocate = deallocate;
    return result;
  }

  entryevo::CarPlayPointerCodec codec() {
    entryevo::CarPlayPointerCodec result;
    result.context = this;
    result.decode = decode;
    result.encode = encode;
    return result;
  }
};

Bytes stockIdentify() {
  const char name[] = "SyntheticCarPlay";
  std::array<std::uint8_t, 64> payload{};
  const int pn = iap2_tlv(payload.data(), payload.size(), 1, name, sizeof(name));
  std::array<std::uint8_t, 64> frame{};
  const int n = iap2_build_frame(frame.data(), frame.size(), 0x1d01,
                                 payload.data(), static_cast<std::size_t>(pn));
  check(n > 0, "Identify fixture builds");
  return Bytes(frame.begin(), frame.begin() + n);
}

struct RawArray {
  std::array<std::uint8_t, 16> bytes{};

  void set(std::uint32_t data, std::int32_t count, std::uint32_t capacity,
           std::uint32_t growth) {
    std::memcpy(bytes.data(), &data, 4);
    std::memcpy(bytes.data() + 4, &count, 4);
    std::memcpy(bytes.data() + 8, &capacity, 4);
    std::memcpy(bytes.data() + 12, &growth, 4);
  }

  std::uint32_t data() const {
    std::uint32_t result = 0;
    std::memcpy(&result, bytes.data(), 4);
    return result;
  }
  std::int32_t count() const {
    std::int32_t result = 0;
    std::memcpy(&result, bytes.data() + 4, 4);
    return result;
  }
  std::uint32_t capacity() const {
    std::uint32_t result = 0;
    std::memcpy(&result, bytes.data() + 8, 4);
    return result;
  }
  std::uint32_t growth() const {
    std::uint32_t result = 0;
    std::memcpy(&result, bytes.data() + 12, 4);
    return result;
  }
};

void arrayCodec() {
  FakeArm32Arena arena;
  entryevo::NmeArrayOwnershipAdapter owner(arena.allocator());
  entryevo::CarPlayNmeArrayAdapter adapter(owner, arena.codec());
  const Bytes source = stockIdentify();
  void* allocation = FakeArm32Arena::allocate(&arena, source.size());
  std::memcpy(allocation, source.data(), source.size());
  const std::uint32_t old_address = FakeArm32Arena::encode(&arena,
      static_cast<std::uint8_t*>(allocation));
  RawArray raw;
  raw.set(old_address, static_cast<std::int32_t>(source.size()),
          static_cast<std::uint32_t>(source.size()), 64);
  const entryevo::NmeArrayReplaceResult result =
      adapter.replace_identify(raw.bytes.data(), 0x0f0e);
  check(result.changed() && raw.data() != old_address &&
            raw.count() == static_cast<std::int32_t>(result.new_size) &&
            raw.capacity() == result.new_size && raw.growth() == 64,
        "ARM32 codec commits pointer count capacity only");
  std::uint8_t* replacement = FakeArm32Arena::decode(&arena, raw.data());
  check(replacement != nullptr && rbe16(replacement + 4) == 0x1d01 &&
            arena.deallocations == 1 && arena.live.size() == 1,
        "ARM32 replacement resolves and releases old native allocation");
  const RawArray before = raw;
  const entryevo::NmeArrayReplaceResult again =
      adapter.replace_identify(raw.bytes.data(), 0x0f0e);
  check(again.status == entryevo::NmeArrayReplaceStatus::kAlreadyDeclared &&
            raw.bytes == before.bytes && arena.deallocations == 1,
        "ARM32 repeated declaration is read-only");

  RawArray malformed;
  malformed.set(0x1000, 20, 10, 64);
  const RawArray saved = malformed;
  check(adapter.replace_identify(malformed.bytes.data(), 0x0f0e).status ==
            entryevo::NmeArrayReplaceStatus::kRejected &&
            malformed.bytes == saved.bytes,
        "ARM32 invalid count and capacity fail closed");
  malformed.set(0xdead0000, 10, 10, 64);
  check(adapter.replace_identify(malformed.bytes.data(), 0x0f0e).status ==
            entryevo::NmeArrayReplaceStatus::kRejected,
        "unknown target pointer is never dereferenced");
  if (replacement != nullptr) {
    FakeArm32Arena::deallocate(&arena, replacement);
  }
}

std::uint32_t observed_count = 0;
std::uint16_t observed_id = 0;
void* observed_iap = nullptr;
int fakeStart(void* iap, std::uint32_t count, const std::uint16_t* ids) {
  observed_iap = iap;
  observed_count = count;
  observed_id = ids != nullptr ? ids[0] : 0;
  return 23;
}

void iapVtable() {
  std::array<void*, 68> vtable{};
  void* iap_storage[1] = {vtable.data()};
  vtable[67] = reinterpret_cast<void*>(&fakeStart);
  check(entryevo::carplay_iap_has_concrete_start(
            iap_storage, reinterpret_cast<void*>(&fakeStart)),
        "fresh IAP concrete slot 67 accepted");
  check(!entryevo::carplay_iap_has_concrete_start(
            iap_storage, reinterpret_cast<void*>(&arrayCodec)),
        "proxy or different concrete implementation rejected");
  check(entryevo::carplay_start_route_guidance(iap_storage, 0x0f0e) == 23 &&
            observed_iap == iap_storage && observed_count == 1 &&
            observed_id == 0x0f0e,
        "Start receives count one and host-order component array");
}

}  // namespace

int main() {
  arrayCodec();
  iapVtable();
  if (failures != 0) {
    std::cerr << failures << " checks failed\n";
    return 1;
  }
  std::cout << "PASS carplay ARM32 array codec and native vtable\n";
  return 0;
}
