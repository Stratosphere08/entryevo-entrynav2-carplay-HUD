#ifndef ENTRYEVO_CARPLAY_ARM32_H
#define ENTRYEVO_CARPLAY_ARM32_H

#include <cstdint>

#include "nme_array_owner.h"

namespace entryevo {

// Explicit codec for the recovered 32-bit NmeArray<uint8_t> layout. The object
// is read and written with memcpy; NativeByteArray is never cast onto target
// memory and no field wider than the target pointer is stored back.
struct CarPlayPointerCodec {
  void* context = nullptr;
  std::uint8_t* (*decode)(void* context, std::uint32_t address) = nullptr;
  std::uint32_t (*encode)(void* context, std::uint8_t* pointer) = nullptr;
};

class CarPlayNmeArrayAdapter {
 public:
  explicit CarPlayNmeArrayAdapter(
      const NmeArrayOwnershipAdapter& owner,
      const CarPlayPointerCodec& pointers = CarPlayPointerCodec());

  NmeArrayReplaceResult replace_identify(void* arm32_array,
                                         std::uint16_t component_id);

  bool read(const void* arm32_array, NativeByteArray* view) const;
  bool commit(void* arm32_array, const NativeByteArray& view) const;

 private:
  const NmeArrayOwnershipAdapter& owner_;
  CarPlayPointerCodec pointers_;
};

// A freshly created object is accepted only when slot 67 is exactly the
// statically recovered concrete implementation. The caller must prove that
// expected_implementation belongs to the loaded libNmeSDK image.
bool carplay_iap_has_concrete_start(const void* iap,
                                    const void* expected_implementation);

// Calls the already validated native ABI: (iap, count, host-order u16 ids).
int carplay_start_route_guidance(void* iap, std::uint16_t component_id);

}  // namespace entryevo

#endif
