#ifndef ENTRYEVO_NME_ARRAY_OWNER_H
#define ENTRYEVO_NME_ARRAY_OWNER_H

#include <cstddef>
#include <cstdint>
#include <string>

namespace entryevo {

// Host-side semantic view of NmeArray<uint8_t>. This is not an ARM32 ABI
// structure and must not be memcpy-cast to the recovered 32-bit target layout.
struct NativeByteArray {
  std::uint8_t* data = nullptr;
  std::int32_t count = 0;
  std::uint32_t capacity = 0;
  std::uint32_t growth = 0;
};

// These two functions must come from one proven, compatible native allocation
// domain. There is deliberately no malloc/free default: using the host or C
// runtime allocator as a guessed Cinemo allocator is not ownership evidence.
struct NmeArrayAllocator {
  void* context = nullptr;
  void* (*allocate)(void* context, std::size_t size) = nullptr;
  void (*deallocate)(void* context, void* allocation) = nullptr;

  bool valid() const { return allocate != nullptr && deallocate != nullptr; }
};

enum class NmeArrayReplaceStatus {
  kReplaced,
  kAlreadyDeclared,
  kRejected,
};

struct NmeArrayReplaceResult {
  NmeArrayReplaceStatus status = NmeArrayReplaceStatus::kRejected;
  std::size_t old_size = 0;
  std::size_t new_size = 0;
  std::string error;

  bool changed() const { return status == NmeArrayReplaceStatus::kReplaced; }
};

// One-way ownership handoff for an already encoded outgoing Identify buffer.
// On kReplaced, the array owns the new native allocation and the old allocation
// has been released exactly once through the supplied matching deallocator.
// There is no rollback after that handoff. Every failure leaves the entire
// source array untouched. This host module does not call a real Cinemo API.
class NmeArrayOwnershipAdapter {
 public:
  explicit NmeArrayOwnershipAdapter(const NmeArrayAllocator& allocator);

  NmeArrayReplaceResult replace_identify(NativeByteArray* array,
                                         std::uint16_t component_id,
                                         std::size_t max_output = 65535) const;

 private:
  NmeArrayAllocator allocator_;
};

}  // namespace entryevo

#endif
