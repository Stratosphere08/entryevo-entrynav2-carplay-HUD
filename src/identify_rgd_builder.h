#ifndef ENTRYEVO_IDENTIFY_RGD_BUILDER_H
#define ENTRYEVO_IDENTIFY_RGD_BUILDER_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace entryevo {

struct IdentifyRebuildResult {
  std::vector<std::uint8_t> bytes;
  bool success = false;
  bool changed = false;
  std::string error;
};

// Builds a separately owned IdentificationInformation message. The source is
// never modified or freed. Existing Group 30 must exactly match the expected
// declaration; malformed input, duplicates, conflicts and output limits fail
// closed with an empty byte vector. max_output cannot exceed the uint16 frame
// length limit. This function does not patch Cinemo memory or send a message.
IdentifyRebuildResult rebuild_identify_with_rgd_strict(
    const std::uint8_t* source,
    std::size_t size,
    std::uint16_t component_id,
    std::size_t max_output = 65535);

}  // namespace entryevo

#endif
