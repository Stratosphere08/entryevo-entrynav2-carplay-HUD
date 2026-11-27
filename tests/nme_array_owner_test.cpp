#include <array>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <map>
#include <string>
#include <vector>

#include "nme_array_owner.h"

extern "C" {
#include "iap2_rgd.h"
}

namespace {

using Bytes = std::vector<std::uint8_t>;
using entryevo::NativeByteArray;
using entryevo::NmeArrayAllocator;
using entryevo::NmeArrayOwnershipAdapter;
using entryevo::NmeArrayReplaceResult;
using entryevo::NmeArrayReplaceStatus;

const std::uint16_t kComponent = 0x0f0e;
int failures = 0;

void check(bool condition, const std::string& name) {
  if (!condition) {
    ++failures;
    std::cerr << "FAIL: " << name << '\n';
  }
}

struct FakeArena {
  std::map<void*, std::size_t> live;
  std::size_t allocations = 0;
  std::size_t deallocations = 0;
  bool fail_allocation = false;
  bool bad_free_seen = false;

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
};

Bytes stockIdentify() {
  const char name[] = "SyntheticCarPlay";
  std::array<std::uint8_t, 64> payload{};
  const int payload_size = iap2_tlv(payload.data(), payload.size(), 0x0001,
                                    name, sizeof(name));
  check(payload_size > 0, "Identify TLV fixture builds");
  std::array<std::uint8_t, 64> frame{};
  const int frame_size = iap2_build_frame(
      frame.data(), frame.size(), 0x1d01, payload.data(),
      static_cast<std::size_t>(payload_size));
  check(frame_size > 0, "Identify frame fixture builds");
  return Bytes(frame.begin(), frame.begin() + frame_size);
}

NativeByteArray makeArray(FakeArena& arena, const Bytes& source) {
  NativeByteArray result;
  result.data = static_cast<std::uint8_t*>(
      FakeArena::allocate(&arena, source.size()));
  check(result.data != nullptr, "fixture native allocation succeeds");
  if (result.data != nullptr) {
    std::memcpy(result.data, source.data(), source.size());
    result.count = static_cast<std::int32_t>(source.size());
    result.capacity = static_cast<std::uint32_t>(source.size());
    result.growth = 64;
  }
  return result;
}

void releaseArray(FakeArena& arena, NativeByteArray* array) {
  if (array->data != nullptr) FakeArena::deallocate(&arena, array->data);
  *array = NativeByteArray{};
}

struct ArraySnapshot {
  NativeByteArray view;
  Bytes bytes;
};

ArraySnapshot snapshot(const NativeByteArray& array) {
  ArraySnapshot result;
  result.view = array;
  if (array.data != nullptr && array.count > 0) {
    result.bytes.assign(array.data, array.data + array.count);
  }
  return result;
}

void expectUnchanged(const NativeByteArray& array, const ArraySnapshot& before,
                     const std::string& name) {
  const ArraySnapshot after = snapshot(array);
  check(after.view.data == before.view.data &&
            after.view.count == before.view.count &&
            after.view.capacity == before.view.capacity &&
            after.view.growth == before.view.growth &&
            after.bytes == before.bytes,
        name + " leaves pointer metadata and bytes unchanged");
}

void successfulHandoffReleasesOldAllocationExactlyOnce() {
  FakeArena arena;
  NmeArrayOwnershipAdapter adapter(arena.allocator());
  NativeByteArray array = makeArray(arena, stockIdentify());
  const ArraySnapshot before = snapshot(array);
  std::uint8_t* const old_data = array.data;

  const NmeArrayReplaceResult result =
      adapter.replace_identify(&array, kComponent);
  check(result.status == NmeArrayReplaceStatus::kReplaced && result.changed() &&
            result.old_size == before.bytes.size() &&
            result.new_size == static_cast<std::size_t>(array.count) &&
            result.new_size > result.old_size,
        "valid Identify performs one-way replacement");
  check(array.data != nullptr && array.data != old_data &&
            array.capacity == result.new_size && array.growth == 64,
        "replacement updates pointer count capacity and preserves growth");
  check(arena.live.count(old_data) == 0 && arena.live.count(array.data) == 1 &&
            arena.deallocations == 1 && !arena.bad_free_seen,
        "old allocation freed once and replacement remains live");
  check(rbe16(array.data + 2) == result.new_size &&
            rbe16(array.data + 4) == 0x1d01,
        "replacement contains exact Identify frame length");

  const ArraySnapshot declared = snapshot(array);
  const std::size_t allocations = arena.allocations;
  const std::size_t deallocations = arena.deallocations;
  const NmeArrayReplaceResult second =
      adapter.replace_identify(&array, kComponent);
  check(second.status == NmeArrayReplaceStatus::kAlreadyDeclared &&
            !second.changed() && second.error.empty(),
        "already declared array needs no handoff");
  expectUnchanged(array, declared, "idempotent replacement");
  check(arena.allocations == allocations && arena.deallocations == deallocations,
        "idempotent replacement performs no allocation or free");

  releaseArray(arena, &array);
  check(arena.live.empty() && !arena.bad_free_seen,
        "native array owner releases replacement without leak or double free");
}

void allocationFailureLeavesOriginalAliveAndUntouched() {
  FakeArena arena;
  NmeArrayOwnershipAdapter adapter(arena.allocator());
  NativeByteArray array = makeArray(arena, stockIdentify());
  const ArraySnapshot before = snapshot(array);
  const std::size_t deallocations = arena.deallocations;
  arena.fail_allocation = true;

  const NmeArrayReplaceResult result =
      adapter.replace_identify(&array, kComponent);
  check(result.status == NmeArrayReplaceStatus::kRejected &&
            !result.error.empty(),
        "native allocation failure is reported");
  expectUnchanged(array, before, "allocation failure");
  check(arena.live.count(array.data) == 1 &&
            arena.deallocations == deallocations && !arena.bad_free_seen,
        "allocation failure retains original ownership");
  releaseArray(arena, &array);
}

void malformedInputAndCapacityLeaveArrayUntouched() {
  FakeArena arena;
  NmeArrayOwnershipAdapter adapter(arena.allocator());
  {
    NativeByteArray array = makeArray(arena, Bytes{0x40});
    const ArraySnapshot before = snapshot(array);
    const NmeArrayReplaceResult result =
        adapter.replace_identify(&array, kComponent);
    check(result.status == NmeArrayReplaceStatus::kRejected,
          "malformed Identify rejected");
    expectUnchanged(array, before, "malformed Identify");
    releaseArray(arena, &array);
  }
  {
    NativeByteArray array = makeArray(arena, stockIdentify());
    const ArraySnapshot before = snapshot(array);
    const NmeArrayReplaceResult result =
        adapter.replace_identify(&array, kComponent, 6);
    check(result.status == NmeArrayReplaceStatus::kRejected,
          "insufficient output capacity rejected");
    expectUnchanged(array, before, "capacity failure");
    releaseArray(arena, &array);
  }
  check(arena.live.empty() && !arena.bad_free_seen,
        "failure paths release fixture allocations exactly once");
}

void invalidViewsAndAllocatorAreRejectedWithoutSideEffects() {
  FakeArena arena;
  NmeArrayOwnershipAdapter adapter(arena.allocator());
  check(adapter.replace_identify(nullptr, kComponent).status ==
            NmeArrayReplaceStatus::kRejected,
        "null array rejected");

  NativeByteArray null_data;
  check(adapter.replace_identify(&null_data, kComponent).status ==
            NmeArrayReplaceStatus::kRejected,
        "null data rejected");

  NativeByteArray array = makeArray(arena, stockIdentify());
  const ArraySnapshot valid = snapshot(array);
  array.count = 0;
  check(adapter.replace_identify(&array, kComponent).status ==
            NmeArrayReplaceStatus::kRejected,
        "zero count rejected");
  array.count = -1;
  check(adapter.replace_identify(&array, kComponent).status ==
            NmeArrayReplaceStatus::kRejected,
        "negative count rejected");
  array.count = static_cast<std::int32_t>(valid.bytes.size());
  array.capacity = static_cast<std::uint32_t>(valid.bytes.size() - 1);
  check(adapter.replace_identify(&array, kComponent).status ==
            NmeArrayReplaceStatus::kRejected,
        "count above capacity rejected");
  array = valid.view;
  expectUnchanged(array, valid, "invalid view restoration");

  NmeArrayAllocator incomplete = arena.allocator();
  incomplete.deallocate = nullptr;
  NmeArrayOwnershipAdapter no_domain(incomplete);
  const ArraySnapshot before = snapshot(array);
  check(no_domain.replace_identify(&array, kComponent).status ==
            NmeArrayReplaceStatus::kRejected,
        "incomplete allocation domain rejected");
  expectUnchanged(array, before, "incomplete allocation domain");

  releaseArray(arena, &array);
  check(arena.live.empty() && !arena.bad_free_seen,
        "invalid argument tests have no allocator side effects");
}

}  // namespace

int main() {
  successfulHandoffReleasesOldAllocationExactlyOnce();
  allocationFailureLeavesOriginalAliveAndUntouched();
  malformedInputAndCapacityLeaveArrayUntouched();
  invalidViewsAndAllocatorAreRejectedWithoutSideEffects();
  if (failures != 0) {
    std::cerr << failures << " NmeArray ownership test(s) failed\n";
    return EXIT_FAILURE;
  }
  std::cout << "All NmeArray ownership handoff tests passed\n";
  return EXIT_SUCCESS;
}
