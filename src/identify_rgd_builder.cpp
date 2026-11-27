// Identification declaration semantics and component builder reference:
// Required Notice: Copyright (c) 2026 nivanikov - EntryNav2 CarPlay Cluster
// Strict whole-message validation and separate ownership are implemented here.

#include "identify_rgd_builder.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <set>

extern "C" {
#include "iap2_rgd.h"
}

namespace entryevo {
namespace {

std::uint16_t be16(const std::uint8_t* p) {
  return static_cast<std::uint16_t>((static_cast<std::uint16_t>(p[0]) << 8U) | p[1]);
}

void put16(std::uint8_t* p, std::uint16_t value) {
  p[0] = static_cast<std::uint8_t>(value >> 8U);
  p[1] = static_cast<std::uint8_t>(value & 0xffU);
}

IdentifyRebuildResult failure(const char* reason) {
  IdentifyRebuildResult result;
  result.error = reason;
  return result;
}

bool append(IdentifyRebuildResult* result, const std::uint8_t* data,
            std::size_t size, std::size_t max_output) {
  if (size == 0) {
    return true;
  }
  if (result->bytes.size() > max_output || size > max_output - result->bytes.size()) {
    return false;
  }
  result->bytes.insert(result->bytes.end(), data, data + size);
  return true;
}

bool append_tlv(IdentifyRebuildResult* result, std::uint16_t id,
                const std::vector<std::uint8_t>& value, std::size_t max_output) {
  if (value.size() > 65535U - 4U) {
    return false;
  }
  const std::uint16_t total = static_cast<std::uint16_t>(value.size() + 4U);
  std::uint8_t header[4];
  put16(header, total);
  put16(header + 2, id);
  return append(result, header, sizeof(header), max_output) &&
         append(result, value.data(), value.size(), max_output);
}

bool message_list(const std::uint8_t* value, std::size_t size,
                  const std::uint16_t* required, std::size_t required_count,
                  std::vector<std::uint8_t>* rebuilt) {
  if (size % 2 != 0) {
    return false;
  }
  std::set<std::uint16_t> ids;
  for (std::size_t offset = 0; offset < size; offset += 2) {
    if (!ids.insert(be16(value + offset)).second) {
      return false;
    }
  }
  rebuilt->clear();
  if (size != 0) {
    rebuilt->assign(value, value + size);
  }
  for (std::size_t i = 0; i < required_count; ++i) {
    if (ids.insert(required[i]).second) {
      const std::size_t offset = rebuilt->size();
      rebuilt->resize(offset + 2);
      put16(rebuilt->data() + offset, required[i]);
    }
  }
  return true;
}

}  // namespace

IdentifyRebuildResult rebuild_identify_with_rgd_strict(
    const std::uint8_t* source, std::size_t size, std::uint16_t component_id,
    std::size_t max_output) {
  if (source == nullptr || size < 6 || component_id == 0 ||
      max_output < 6 || max_output > 65535) {
    return failure("invalid argument");
  }
  if (source[0] != 0x40 || source[1] != 0x40 || be16(source + 4) != 0x1d01) {
    return failure("not IdentificationInformation");
  }
  if (be16(source + 2) != size) {
    return failure("frame length is not exact");
  }

  std::array<std::uint8_t, 128> expected_storage{};
  const int expected_size =
      rgd_build_component(expected_storage.data(), expected_storage.size(), component_id);
  if (expected_size <= 0) {
    return failure("cannot build expected component");
  }

  IdentifyRebuildResult result;
  result.success = false;
  result.bytes.assign(source, source + 6);
  bool have_sent = false;
  bool have_received = false;
  bool have_component = false;
  const std::uint16_t sent_required[] = {0x5200, 0x5203};
  const std::uint16_t received_required[] = {0x5201, 0x5202, 0x5204};
  std::size_t offset = 6;
  while (offset < size) {
    if (size - offset < 4) {
      return failure("trailing TLV header");
    }
    const std::size_t total = be16(source + offset);
    const std::uint16_t id = be16(source + offset + 2);
    if (total < 4 || total > size - offset) {
      return failure("invalid TLV length");
    }
    const std::uint8_t* value = source + offset + 4;
    const std::size_t value_size = total - 4;

    if (id == 0x0006 || id == 0x0007) {
      bool* present = id == 0x0006 ? &have_sent : &have_received;
      if (*present) {
        return failure("duplicate message list");
      }
      *present = true;
      std::vector<std::uint8_t> rebuilt;
      const bool valid = id == 0x0006
          ? message_list(value, value_size, sent_required, 2, &rebuilt)
          : message_list(value, value_size, received_required, 3, &rebuilt);
      if (!valid) {
        return failure("invalid or duplicate message list");
      }
      if (!append_tlv(&result, id, rebuilt, max_output)) {
        return failure("output limit");
      }
    } else if (id == 0x001e) {
      if (have_component) {
        return failure("duplicate Group 30");
      }
      have_component = true;
      if (total != static_cast<std::size_t>(expected_size) ||
          std::memcmp(source + offset, expected_storage.data(), total) != 0) {
        return failure("existing Group 30 does not match expected declaration");
      }
      if (!append(&result, source + offset, total, max_output)) {
        return failure("output limit");
      }
    } else if (!append(&result, source + offset, total, max_output)) {
      return failure("output limit");
    }
    offset += total;
  }

  if (!have_sent) {
    std::vector<std::uint8_t> rebuilt;
    message_list(nullptr, 0, sent_required, 2, &rebuilt);
    if (!append_tlv(&result, 0x0006, rebuilt, max_output)) {
      return failure("output limit");
    }
  }
  if (!have_received) {
    std::vector<std::uint8_t> rebuilt;
    message_list(nullptr, 0, received_required, 3, &rebuilt);
    if (!append_tlv(&result, 0x0007, rebuilt, max_output)) {
      return failure("output limit");
    }
  }
  if (!have_component &&
      !append(&result, expected_storage.data(), static_cast<std::size_t>(expected_size),
              max_output)) {
    return failure("output limit");
  }
  if (result.bytes.size() > 65535) {
    return failure("frame length overflow");
  }
  put16(result.bytes.data() + 2, static_cast<std::uint16_t>(result.bytes.size()));
  result.changed =
      result.bytes != std::vector<std::uint8_t>(source, source + size);
  result.success = true;
  return result;
}

}  // namespace entryevo
