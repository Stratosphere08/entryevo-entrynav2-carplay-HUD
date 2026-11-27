// Required Notice: Copyright (c) 2026 nivanikov - EntryNav2 CarPlay Cluster
// Recovered ABI reference only; bounds and explicit target codecs are new.

#include "carplay_arm32.h"

#include <cstring>
#include <limits>

namespace entryevo {
namespace {

const std::size_t kDataOffset = 0;
const std::size_t kCountOffset = 4;
const std::size_t kCapacityOffset = 8;
const std::size_t kStartSlot = 67;

using StartRouteGuidance = int (*)(void*, std::uint32_t, const std::uint16_t*);

}  // namespace

CarPlayNmeArrayAdapter::CarPlayNmeArrayAdapter(
    const NmeArrayOwnershipAdapter& owner,
    const CarPlayPointerCodec& pointers)
    : owner_(owner), pointers_(pointers) {}

bool CarPlayNmeArrayAdapter::read(const void* arm32_array,
                                  NativeByteArray* view) const {
  if (arm32_array == nullptr || view == nullptr) {
    return false;
  }
  const std::uint8_t* const raw =
      static_cast<const std::uint8_t*>(arm32_array);
  std::uint32_t data_address = 0;
  std::int32_t count = 0;
  std::uint32_t capacity = 0;
  std::uint32_t growth = 0;
  std::memcpy(&data_address, raw + kDataOffset, sizeof(data_address));
  std::memcpy(&count, raw + kCountOffset, sizeof(count));
  std::memcpy(&capacity, raw + kCapacityOffset, sizeof(capacity));
  std::memcpy(&growth, raw + 12, sizeof(growth));
  if (data_address < 0x1000U || count <= 0 ||
      static_cast<std::uint32_t>(count) > capacity || capacity > 65535U) {
    return false;
  }
  std::uint8_t* const data = pointers_.decode
      ? pointers_.decode(pointers_.context, data_address)
      : reinterpret_cast<std::uint8_t*>(
            static_cast<std::uintptr_t>(data_address));
  if (data == nullptr) {
    return false;
  }
  view->data = data;
  view->count = count;
  view->capacity = capacity;
  view->growth = growth;
  return true;
}

bool CarPlayNmeArrayAdapter::commit(void* arm32_array,
                                    const NativeByteArray& view) const {
  if (arm32_array == nullptr || view.data == nullptr || view.count <= 0 ||
      static_cast<std::uint32_t>(view.count) > view.capacity ||
      view.capacity > 65535U) {
    return false;
  }
  const std::uintptr_t native_address =
      reinterpret_cast<std::uintptr_t>(view.data);
  const std::uint32_t stored_address = pointers_.encode
      ? pointers_.encode(pointers_.context, view.data)
      : native_address <= std::numeric_limits<std::uint32_t>::max()
            ? static_cast<std::uint32_t>(native_address)
            : 0U;
  if (stored_address < 0x1000U) {
    return false;
  }
  std::uint8_t* const writable = static_cast<std::uint8_t*>(arm32_array);
  std::memcpy(writable + kDataOffset, &stored_address,
              sizeof(stored_address));
  std::memcpy(writable + kCountOffset, &view.count, sizeof(view.count));
  std::memcpy(writable + kCapacityOffset, &view.capacity,
              sizeof(view.capacity));
  return true;
}

NmeArrayReplaceResult CarPlayNmeArrayAdapter::replace_identify(
    void* arm32_array, std::uint16_t component_id) {
  NativeByteArray view;
  if (!read(arm32_array, &view)) {
    NmeArrayReplaceResult invalid;
    invalid.error = "invalid ARM32 array view";
    return invalid;
  }
  const NmeArrayReplaceResult result =
      owner_.replace_identify(&view, component_id);
  if (result.changed() && !commit(arm32_array, view)) {
    NmeArrayReplaceResult fatal;
    fatal.error = "replacement does not fit the ARM32 array representation";
    return fatal;
  }
  return result;
}

bool carplay_iap_has_concrete_start(const void* iap,
                                    const void* expected_implementation) {
  if (iap == nullptr || expected_implementation == nullptr) {
    return false;
  }
  void* const* const vtable =
      *static_cast<void* const* const*>(iap);
  return vtable != nullptr && vtable[kStartSlot] == expected_implementation;
}

int carplay_start_route_guidance(void* iap, std::uint16_t component_id) {
  if (iap == nullptr) {
    return 11;
  }
  void* const* const vtable = *static_cast<void***>(iap);
  if (vtable == nullptr || vtable[kStartSlot] == nullptr) {
    return 11;
  }
  StartRouteGuidance start = nullptr;
  static_assert(sizeof(start) == sizeof(vtable[kStartSlot]),
                "native function pointer representation");
  std::memcpy(&start, &vtable[kStartSlot], sizeof(start));
  const std::uint16_t ids[1] = {component_id};
  return start(iap, 1, ids);
}

}  // namespace entryevo
