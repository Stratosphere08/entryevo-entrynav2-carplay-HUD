#ifndef ENTRYEVO_GUIDANCE_DATAGRAM_H
#define ENTRYEVO_GUIDANCE_DATAGRAM_H

#include <cstddef>
#include <cstdint>
#include <string>

namespace entryevo {

// Versioned adapter payload inspired by the upstream key/value datagram. Text
// is percent-encoded, so delimiters cannot inject fields. This encoder is for
// the new F54 adapter and is not a claim of wire compatibility with an upstream
// receiver that does not implement the same decoding rules.
struct GuidanceDatagram {
  bool guiding = false;
  int maneuver_type = 1;
  int distance_unit = 1;
  std::int64_t distance_m = 0;
  std::string distance_text;
  std::string road;
  int roundabout_exit = 0;
  std::string lanes;
  int next_maneuver_type = -1;
  std::int64_t step_length_m = 0;
  int junction_type = 0;
  int exit_angle = 1000;
  std::string junction_angles;
};

struct EncodedDatagram {
  std::string bytes;
  bool valid = false;
  bool truncated = false;
};

// Shared validation for adapters that consume the upstream fixed-size strings.
bool valid_utf8_text(const std::string& input);

// Never returns more than max_size bytes. Mandatory fields are either complete
// or the whole datagram fails. Long text is truncated at an entire UTF-8 code
// point and never inside a percent escape. Optional fields are omitted whole
// when they do not fit. Invalid UTF-8 and negative distances are rejected.
EncodedDatagram encode_guidance_datagram(const GuidanceDatagram& guidance,
                                         std::size_t max_size);

// Strict decoder for host tests and the future local receiver. It rejects
// duplicate/unknown keys, malformed escapes, invalid UTF-8 and invalid numbers.
bool decode_guidance_datagram(const std::string& bytes,
                              GuidanceDatagram* guidance,
                              std::string* error = nullptr);

}  // namespace entryevo

#endif
