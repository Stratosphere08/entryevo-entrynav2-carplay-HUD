// Datagram semantics reference: nivanikov/EntryNav2-CarPlay-Cluster.
// Required Notice: Copyright (c) 2026 nivanikov - EntryNav2 CarPlay Cluster
// This bounded percent-encoded form is a new adapter contract, not the upstream
// receiver's unescaped wire format. See THIRD_PARTY_NOTICES.md.

#include "guidance_datagram.h"

#include <cerrno>
#include <climits>
#include <cstdlib>
#include <limits>

namespace entryevo {
namespace {

const char kHex[] = "0123456789ABCDEF";

bool fail(std::string* error, const char* reason) {
  if (error != nullptr) {
    *error = reason;
  }
  return false;
}

bool utf8_sequence_length(const std::string& input, std::size_t offset,
                          std::size_t* length) {
  const unsigned char first = static_cast<unsigned char>(input[offset]);
  if (first <= 0x7fU) {
    *length = 1;
    return true;
  }

  std::size_t count = 0;
  std::uint32_t codepoint = 0;
  std::uint32_t minimum = 0;
  if (first >= 0xc2U && first <= 0xdfU) {
    count = 2;
    codepoint = first & 0x1fU;
    minimum = 0x80U;
  } else if (first >= 0xe0U && first <= 0xefU) {
    count = 3;
    codepoint = first & 0x0fU;
    minimum = 0x800U;
  } else if (first >= 0xf0U && first <= 0xf4U) {
    count = 4;
    codepoint = first & 0x07U;
    minimum = 0x10000U;
  } else {
    return false;
  }
  if (offset > input.size() || count > input.size() - offset) {
    return false;
  }
  for (std::size_t i = 1; i < count; ++i) {
    const unsigned char next = static_cast<unsigned char>(input[offset + i]);
    if ((next & 0xc0U) != 0x80U) {
      return false;
    }
    codepoint = (codepoint << 6U) | (next & 0x3fU);
  }
  if (codepoint < minimum || codepoint > 0x10ffffU ||
      (codepoint >= 0xd800U && codepoint <= 0xdfffU)) {
    return false;
  }
  *length = count;
  return true;
}

bool valid_utf8(const std::string& input) {
  std::size_t offset = 0;
  while (offset < input.size()) {
    std::size_t length = 0;
    if (!utf8_sequence_length(input, offset, &length)) {
      return false;
    }
    offset += length;
  }
  return true;
}

std::string encoded_codepoint(const std::string& input, std::size_t offset,
                              std::size_t length) {
  const unsigned char first = static_cast<unsigned char>(input[offset]);
  if (length == 1 && first >= 0x20U && first <= 0x7eU && first != '%' &&
      first != ';' && first != '=') {
    return input.substr(offset, 1);
  }
  std::string result;
  result.reserve(length * 3);
  for (std::size_t i = 0; i < length; ++i) {
    const unsigned char byte = static_cast<unsigned char>(input[offset + i]);
    result.push_back('%');
    result.push_back(kHex[byte >> 4U]);
    result.push_back(kHex[byte & 0x0fU]);
  }
  return result;
}

bool encode_text_complete(const std::string& input, std::string* encoded) {
  encoded->clear();
  std::size_t offset = 0;
  while (offset < input.size()) {
    std::size_t length = 0;
    if (!utf8_sequence_length(input, offset, &length)) {
      return false;
    }
    *encoded += encoded_codepoint(input, offset, length);
    offset += length;
  }
  return true;
}

class Builder {
 public:
  Builder(std::size_t capacity, EncodedDatagram* result)
      : capacity_(capacity), result_(result) {}

  bool literal(const std::string& text) {
    if (text.size() > capacity_ - result_->bytes.size()) {
      result_->valid = false;
      result_->bytes.clear();
      return false;
    }
    result_->bytes += text;
    return true;
  }

  bool text_field(char key, const std::string& value) {
    const std::string prefix = std::string(";") + key + "=";
    if (!literal(prefix)) {
      return false;
    }
    std::size_t offset = 0;
    while (offset < value.size()) {
      std::size_t length = 0;
      if (!utf8_sequence_length(value, offset, &length)) {
        result_->valid = false;
        result_->bytes.clear();
        return false;
      }
      const std::string token = encoded_codepoint(value, offset, length);
      if (token.size() > capacity_ - result_->bytes.size()) {
        result_->truncated = true;
        break;
      }
      result_->bytes += token;
      offset += length;
    }
    return true;
  }

  void optional(const std::string& field) {
    if (field.size() <= capacity_ - result_->bytes.size()) {
      result_->bytes += field;
    } else {
      result_->truncated = true;
    }
  }

 private:
  std::size_t capacity_;
  EncodedDatagram* result_;
};

int hex_value(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

bool decode_text(const std::string& input, std::string* decoded,
                 std::string* error) {
  decoded->clear();
  for (std::size_t i = 0; i < input.size();) {
    const unsigned char byte = static_cast<unsigned char>(input[i]);
    if (byte == '%') {
      if (input.size() - i < 3) {
        return fail(error, "truncated percent escape");
      }
      const int high = hex_value(input[i + 1]);
      const int low = hex_value(input[i + 2]);
      if (high < 0 || low < 0) {
        return fail(error, "invalid percent escape");
      }
      decoded->push_back(static_cast<char>((high << 4) | low));
      i += 3;
    } else {
      if (byte < 0x20U || byte > 0x7eU || byte == '=') {
        return fail(error, "non-canonical raw text byte");
      }
      decoded->push_back(input[i]);
      ++i;
    }
  }
  if (!valid_utf8(*decoded)) {
    return fail(error, "decoded text is not valid UTF-8");
  }
  return true;
}

bool parse_number(const std::string& input, std::int64_t minimum,
                  std::int64_t maximum, std::int64_t* value,
                  std::string* error) {
  if (input.empty()) {
    return fail(error, "empty number");
  }
  std::size_t digit = input[0] == '-' ? 1U : 0U;
  if (digit == input.size()) {
    return fail(error, "number has no digits");
  }
  for (; digit < input.size(); ++digit) {
    if (input[digit] < '0' || input[digit] > '9') {
      return fail(error, "number is not canonical decimal");
    }
  }
  errno = 0;
  char* end = nullptr;
  const long long parsed = std::strtoll(input.c_str(), &end, 10);
  if (errno == ERANGE || end != input.c_str() + input.size() ||
      parsed < minimum || parsed > maximum) {
    return fail(error, "invalid or out-of-range number");
  }
  *value = static_cast<std::int64_t>(parsed);
  return true;
}

bool known_key(char key) {
  switch (key) {
    case 'G': case 'T': case 'U': case 'M': case 'D': case 'R':
    case 'E': case 'L': case 'N': case 'S': case 'J': case 'A': case 'K':
      return true;
    default:
      return false;
  }
}

}  // namespace

bool valid_utf8_text(const std::string& input) {
  return valid_utf8(input);
}

EncodedDatagram encode_guidance_datagram(const GuidanceDatagram& guidance,
                                         std::size_t max_size) {
  EncodedDatagram result;
  result.valid = true;
  if (guidance.distance_m < 0 || guidance.step_length_m < 0 ||
      guidance.maneuver_type < 0 || guidance.distance_unit < 0 ||
      guidance.distance_unit > 255 || guidance.roundabout_exit < 0 ||
      guidance.next_maneuver_type < -1 || guidance.junction_type < 0 ||
      guidance.junction_type > 255 || !valid_utf8(guidance.distance_text) ||
      !valid_utf8(guidance.road) || !valid_utf8(guidance.lanes) ||
      !valid_utf8(guidance.junction_angles)) {
    result.valid = false;
    return result;
  }

  Builder builder(max_size, &result);
  const std::string prefix =
      "G=" + std::to_string(guidance.guiding ? 1 : 0) +
      ";T=" + std::to_string(guidance.maneuver_type) +
      ";U=" + std::to_string(guidance.distance_unit) +
      ";M=" + std::to_string(guidance.distance_m);
  if (!builder.literal(prefix) || !builder.text_field('D', guidance.distance_text) ||
      !builder.text_field('R', guidance.road)) {
    result.valid = false;
    result.bytes.clear();
    return result;
  }

  if (guidance.roundabout_exit > 0) {
    builder.optional(";E=" + std::to_string(guidance.roundabout_exit));
  }
  if (!guidance.lanes.empty()) {
    std::string encoded;
    if (!encode_text_complete(guidance.lanes, &encoded)) {
      result.valid = false;
      result.bytes.clear();
      return result;
    }
    builder.optional(";L=" + encoded);
  }
  if (guidance.next_maneuver_type >= 0) {
    builder.optional(";N=" + std::to_string(guidance.next_maneuver_type));
  }
  if (guidance.step_length_m > 0) {
    builder.optional(";S=" + std::to_string(guidance.step_length_m));
  }
  if (guidance.junction_type > 0) {
    builder.optional(";J=" + std::to_string(guidance.junction_type));
  }
  if (guidance.exit_angle >= -360 && guidance.exit_angle <= 360) {
    builder.optional(";A=" + std::to_string(guidance.exit_angle));
  }
  if (!guidance.junction_angles.empty()) {
    std::string encoded;
    if (!encode_text_complete(guidance.junction_angles, &encoded)) {
      result.valid = false;
      result.bytes.clear();
      return result;
    }
    builder.optional(";K=" + encoded);
  }
  return result;
}

bool decode_guidance_datagram(const std::string& bytes,
                              GuidanceDatagram* guidance,
                              std::string* error) {
  if (guidance == nullptr) {
    return fail(error, "null output");
  }
  if (bytes.empty()) {
    return fail(error, "empty datagram");
  }

  GuidanceDatagram decoded;
  bool seen[256] = {};
  std::size_t offset = 0;
  while (offset < bytes.size()) {
    const std::size_t semicolon = bytes.find(';', offset);
    const std::size_t end = semicolon == std::string::npos ? bytes.size() : semicolon;
    const std::string field = bytes.substr(offset, end - offset);
    if (field.size() < 3 || field[1] != '=' || !known_key(field[0])) {
      return fail(error, "malformed or unknown field");
    }
    const unsigned char key = static_cast<unsigned char>(field[0]);
    if (seen[key]) {
      return fail(error, "duplicate field");
    }
    seen[key] = true;
    const std::string value = field.substr(2);
    std::int64_t number = 0;
    switch (field[0]) {
      case 'G': {
        if (!parse_number(value, 0, 1, &number, error)) return false;
        decoded.guiding = number != 0;
        break;
      }
      case 'T':
        if (!parse_number(value, 0, INT_MAX, &number, error)) return false;
        decoded.maneuver_type = static_cast<int>(number);
        break;
      case 'U':
        if (!parse_number(value, 0, 255, &number, error)) return false;
        decoded.distance_unit = static_cast<int>(number);
        break;
      case 'M':
        if (!parse_number(value, 0, std::numeric_limits<std::int64_t>::max(),
                          &number, error)) return false;
        decoded.distance_m = number;
        break;
      case 'D':
        if (!decode_text(value, &decoded.distance_text, error)) return false;
        break;
      case 'R':
        if (!decode_text(value, &decoded.road, error)) return false;
        break;
      case 'E':
        if (!parse_number(value, 0, INT_MAX, &number, error)) return false;
        decoded.roundabout_exit = static_cast<int>(number);
        break;
      case 'L':
        if (!decode_text(value, &decoded.lanes, error)) return false;
        break;
      case 'N':
        if (!parse_number(value, -1, INT_MAX, &number, error)) return false;
        decoded.next_maneuver_type = static_cast<int>(number);
        break;
      case 'S':
        if (!parse_number(value, 0, std::numeric_limits<std::int64_t>::max(),
                          &number, error)) return false;
        decoded.step_length_m = number;
        break;
      case 'J':
        if (!parse_number(value, 0, 255, &number, error)) return false;
        decoded.junction_type = static_cast<int>(number);
        break;
      case 'A':
        if (!parse_number(value, -360, 360, &number, error)) return false;
        decoded.exit_angle = static_cast<int>(number);
        break;
      case 'K':
        if (!decode_text(value, &decoded.junction_angles, error)) return false;
        break;
      default:
        return fail(error, "unknown field");
    }
    if (semicolon == std::string::npos) {
      break;
    }
    offset = semicolon + 1;
    if (offset == bytes.size()) {
      return fail(error, "trailing separator");
    }
  }

  const char required[] = {'G', 'T', 'U', 'M', 'D', 'R'};
  for (char key : required) {
    if (!seen[static_cast<unsigned char>(key)]) {
      return fail(error, "missing mandatory field");
    }
  }
  *guidance = decoded;
  if (error != nullptr) {
    error->clear();
  }
  return true;
}

}  // namespace entryevo
