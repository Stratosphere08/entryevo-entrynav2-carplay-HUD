// Native allocation-domain boundary and Identify handoff design reference:
// Required Notice: Copyright (c) 2026 nivanikov - EntryNav2 CarPlay Cluster
// No native allocator is guessed or called by this host-side implementation.

#include "nme_array_owner.h"

#include <cstring>

#include "identify_rgd_builder.h"

namespace entryevo {
namespace {

NmeArrayReplaceResult rejected(const char* reason) {
  NmeArrayReplaceResult result;
  result.error = reason;
  return result;
}

}  // namespace

NmeArrayOwnershipAdapter::NmeArrayOwnershipAdapter(
    const NmeArrayAllocator& allocator)
    : allocator_(allocator) {}

NmeArrayReplaceResult NmeArrayOwnershipAdapter::replace_identify(
    NativeByteArray* array, std::uint16_t component_id,
    std::size_t max_output) const {
  if (array == nullptr || !allocator_.valid()) {
    return rejected("array or allocator is invalid");
  }
  if (array->data == nullptr || array->count <= 0 ||
      static_cast<std::uint32_t>(array->count) > array->capacity) {
    return rejected("native array view is invalid");
  }

  const std::size_t source_size = static_cast<std::size_t>(array->count);
  IdentifyRebuildResult rebuilt = rebuild_identify_with_rgd_strict(
      array->data, source_size, component_id, max_output);
  if (!rebuilt.success) {
    NmeArrayReplaceResult result = rejected(rebuilt.error.c_str());
    result.old_size = source_size;
    return result;
  }
  if (!rebuilt.changed) {
    NmeArrayReplaceResult result;
    result.status = NmeArrayReplaceStatus::kAlreadyDeclared;
    result.old_size = source_size;
    result.new_size = source_size;
    return result;
  }

  void* allocation = allocator_.allocate(allocator_.context, rebuilt.bytes.size());
  if (allocation == nullptr) {
    NmeArrayReplaceResult result = rejected("native allocation failed");
    result.old_size = source_size;
    result.new_size = rebuilt.bytes.size();
    return result;
  }
  std::memcpy(allocation, rebuilt.bytes.data(), rebuilt.bytes.size());

  std::uint8_t* const old_data = array->data;
  array->data = static_cast<std::uint8_t*>(allocation);
  array->count = static_cast<std::int32_t>(rebuilt.bytes.size());
  array->capacity = static_cast<std::uint32_t>(rebuilt.bytes.size());
  allocator_.deallocate(allocator_.context, old_data);

  NmeArrayReplaceResult result;
  result.status = NmeArrayReplaceStatus::kReplaced;
  result.old_size = source_size;
  result.new_size = rebuilt.bytes.size();
  return result;
}

}  // namespace entryevo
