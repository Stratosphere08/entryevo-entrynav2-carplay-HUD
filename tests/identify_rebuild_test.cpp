#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <iostream>
#include <set>
#include <string>
#include <vector>

#include "identify_rgd_builder.h"

extern "C" {
#include "iap2_rgd.h"
}

namespace {

using Bytes = std::vector<std::uint8_t>;
using entryevo::IdentifyRebuildResult;

const std::uint16_t kComponent = 0x0f0e;
int failures = 0;

void check(bool condition, const std::string& name) {
  if (!condition) {
    ++failures;
    std::cerr << "FAIL: " << name << '\n';
  }
}

struct TlvSpec {
  std::uint16_t id;
  Bytes value;
};

Bytes ids(std::initializer_list<std::uint16_t> values) {
  Bytes result;
  for (std::initializer_list<std::uint16_t>::const_iterator it = values.begin();
       it != values.end(); ++it) {
    const std::size_t offset = result.size();
    result.resize(offset + 2);
    wbe16(result.data() + offset, *it);
  }
  return result;
}

Bytes component(std::uint16_t component_id) {
  std::array<std::uint8_t, 256> storage{};
  const int size = rgd_build_component(storage.data(), storage.size(), component_id);
  check(size > 0, "upstream component fixture builds");
  return Bytes(storage.begin(), storage.begin() + size);
}

Bytes identify(const std::vector<TlvSpec>& tlvs) {
  std::array<std::uint8_t, 2048> payload{};
  std::size_t payload_size = 0;
  for (std::vector<TlvSpec>::const_iterator it = tlvs.begin(); it != tlvs.end(); ++it) {
    const int written = iap2_tlv(payload.data() + payload_size,
                                 payload.size() - payload_size, it->id,
                                 it->value.data(), it->value.size());
    check(written > 0, "upstream TLV fixture builds");
    payload_size += static_cast<std::size_t>(written);
  }
  std::array<std::uint8_t, 2048> frame{};
  const int frame_size = iap2_build_frame(frame.data(), frame.size(), 0x1d01,
                                          payload.data(), payload_size);
  check(frame_size > 0, "upstream Identify fixture builds");
  return Bytes(frame.begin(), frame.begin() + frame_size);
}

TlvSpec nameParameter() {
  const char value[] = "SyntheticCarPlay";
  TlvSpec result;
  result.id = 0x0001;
  result.value.assign(value, value + sizeof(value));
  return result;
}

Bytes stockIdentify(bool include_lists, bool include_component,
                    std::uint16_t component_id = kComponent) {
  std::vector<TlvSpec> tlvs;
  tlvs.push_back(nameParameter());
  if (include_lists) {
    TlvSpec sent = {0x0006, ids({0xaa01})};
    TlvSpec received = {0x0007, ids({0xaa02})};
    tlvs.push_back(sent);
    tlvs.push_back(received);
  }
  if (include_component) {
    TlvSpec group = {0x001e, Bytes()};
    const Bytes complete = component(component_id);
    group.value.assign(complete.begin() + 4, complete.end());
    tlvs.push_back(group);
  }
  return identify(tlvs);
}

void setFrameLength(Bytes* frame) {
  check(frame->size() <= 65535, "fixture length fits uint16");
  wbe16(frame->data() + 2, static_cast<std::uint16_t>(frame->size()));
}

IdentifyRebuildResult rebuild(const Bytes& source,
                              std::size_t max_output = 65535) {
  return entryevo::rebuild_identify_with_rgd_strict(
      source.data(), source.size(), kComponent, max_output);
}

void expectFailure(const IdentifyRebuildResult& result, const std::string& name) {
  check(!result.success && result.bytes.empty() && !result.changed &&
            !result.error.empty(),
        name + " fails closed without partial bytes");
}

void checkList(const Bytes& message, std::uint16_t id,
               std::initializer_list<std::uint16_t> required) {
  std::size_t size = 0;
  const std::uint8_t* value = iap2_tlv_find(message.data() + 6, message.size() - 6,
                                            id, &size);
  check(value != nullptr && size % 2 == 0, "declared message list exists and is aligned");
  if (value == nullptr || size % 2 != 0) return;
  std::set<std::uint16_t> present;
  for (std::size_t offset = 0; offset < size; offset += 2) {
    present.insert(rbe16(value + offset));
  }
  for (std::initializer_list<std::uint16_t>::const_iterator it = required.begin();
       it != required.end(); ++it) {
    check(present.count(*it) == 1, "required RGD message ID is declared");
  }
}

void checkValidDeclarations(const Bytes& message) {
  check(message.size() >= 6 && message[0] == 0x40 && message[1] == 0x40 &&
            rbe16(message.data() + 2) == message.size() &&
            rbe16(message.data() + 4) == 0x1d01,
        "rebuilt frame has exact length and Identify message ID");
  if (message.size() < 6) return;
  checkList(message, 0x0006, {0x5200, 0x5203});
  checkList(message, 0x0007, {0x5201, 0x5202, 0x5204});
  std::size_t group_value_size = 0;
  const std::uint8_t* group_value = iap2_tlv_find(
      message.data() + 6, message.size() - 6, 0x001e, &group_value_size);
  const Bytes expected = component(kComponent);
  check(group_value != nullptr && group_value_size + 4 == expected.size() &&
            std::memcmp(group_value - 4, expected.data(), expected.size()) == 0,
        "Group 30 exactly matches upstream component declaration");
}

void standardIdentifyIsCopiedAndDeclared() {
  Bytes source = stockIdentify(true, false);
  const Bytes original = source;
  const IdentifyRebuildResult result = rebuild(source);
  check(result.success && result.changed && !result.error.empty() == false,
        "stock Identify rebuild succeeds and reports a change");
  check(source == original, "source Identify remains byte-for-byte unchanged");
  check(result.bytes.data() != source.data(), "result owns storage independent of source");
  checkValidDeclarations(result.bytes);

  const Bytes rebuilt = result.bytes;
  source[0] ^= 0xff;
  check(result.bytes == rebuilt, "later source mutation cannot alter rebuilt result");

  const IdentifyRebuildResult second = rebuild(result.bytes);
  check(second.success && !second.changed && second.bytes == result.bytes,
        "second strict rebuild is byte-identical and unchanged");
}

void missingListsAreCreated() {
  const Bytes source = stockIdentify(false, false);
  const IdentifyRebuildResult result = rebuild(source);
  check(result.success && result.changed, "Identify without either message list succeeds");
  checkValidDeclarations(result.bytes);

  std::vector<TlvSpec> tlvs;
  tlvs.push_back(nameParameter());
  TlvSpec sent = {0x0006, Bytes()};
  TlvSpec received = {0x0007, Bytes()};
  tlvs.push_back(sent);
  tlvs.push_back(received);
  const IdentifyRebuildResult empty_lists = rebuild(identify(tlvs));
  check(empty_lists.success, "present but empty message lists are populated");
  checkValidDeclarations(empty_lists.bytes);
}

void groupThirtyMustBeUniqueAndExact() {
  const Bytes valid = stockIdentify(true, true);
  const IdentifyRebuildResult accepted = rebuild(valid);
  check(accepted.success && accepted.changed, "valid pre-existing Group 30 is accepted");
  checkValidDeclarations(accepted.bytes);

  expectFailure(rebuild(stockIdentify(true, true, 0x1234)),
                "conflicting Group 30 component ID");

  Bytes duplicate = stockIdentify(true, true);
  const Bytes group = component(kComponent);
  duplicate.insert(duplicate.end(), group.begin(), group.end());
  setFrameLength(&duplicate);
  expectFailure(rebuild(duplicate), "duplicate Group 30");
}

void malformedListsAreRejected() {
  {
    std::vector<TlvSpec> tlvs;
    tlvs.push_back(nameParameter());
    TlvSpec odd = {0x0006, Bytes(1, 0x52)};
    tlvs.push_back(odd);
    expectFailure(rebuild(identify(tlvs)), "odd-length message list");
  }
  {
    std::vector<TlvSpec> tlvs;
    tlvs.push_back(nameParameter());
    TlvSpec duplicate = {0x0006, ids({0x5200, 0x5200})};
    tlvs.push_back(duplicate);
    expectFailure(rebuild(identify(tlvs)), "duplicate message ID in list");
  }
  {
    std::vector<TlvSpec> tlvs;
    tlvs.push_back(nameParameter());
    TlvSpec first = {0x0006, ids({0xaa01})};
    TlvSpec second = {0x0006, ids({0xaa02})};
    tlvs.push_back(first);
    tlvs.push_back(second);
    expectFailure(rebuild(identify(tlvs)), "duplicate message-list TLV");
  }
}

void malformedFramesAndTlvsAreRejected() {
  const Bytes valid = stockIdentify(true, false);
  {
    Bytes input = valid;
    input[0] = 0x41;
    expectFailure(rebuild(input), "bad synchronization byte");
  }
  {
    Bytes input = valid;
    wbe16(input.data() + 4, 0x1d02);
    expectFailure(rebuild(input), "wrong message ID");
  }
  {
    Bytes input = valid;
    wbe16(input.data() + 2, static_cast<std::uint16_t>(input.size() - 1));
    expectFailure(rebuild(input), "declared frame length too short");
  }
  {
    Bytes input = valid;
    wbe16(input.data() + 2, static_cast<std::uint16_t>(input.size() + 1));
    expectFailure(rebuild(input), "declared frame length too long");
  }
  {
    Bytes input = valid;
    input.push_back(0);
    setFrameLength(&input);
    expectFailure(rebuild(input), "trailing byte after complete TLVs");
  }
  {
    Bytes input = valid;
    const std::uint8_t short_tlv[] = {0x00, 0x03, 0x00, 0x09};
    input.insert(input.end(), short_tlv, short_tlv + sizeof(short_tlv));
    setFrameLength(&input);
    expectFailure(rebuild(input), "TLV length below header size");
  }
  {
    Bytes input = valid;
    const std::uint8_t oversized_tlv[] = {0xff, 0xff, 0x00, 0x09};
    input.insert(input.end(), oversized_tlv, oversized_tlv + sizeof(oversized_tlv));
    setFrameLength(&input);
    expectFailure(rebuild(input), "TLV length beyond containing frame");
  }
}

void argumentsAndCapacityFailClosed() {
  const Bytes source = stockIdentify(true, false);
  const IdentifyRebuildResult complete = rebuild(source);
  check(complete.success, "capacity fixture rebuild succeeds");
  if (!complete.success) return;

  expectFailure(entryevo::rebuild_identify_with_rgd_strict(
                    nullptr, 0, kComponent),
                "null empty source");
  expectFailure(entryevo::rebuild_identify_with_rgd_strict(
                    nullptr, source.size(), kComponent),
                "null nonempty source");
  expectFailure(entryevo::rebuild_identify_with_rgd_strict(
                    source.data(), 0, kComponent),
                "zero-sized source");
  expectFailure(entryevo::rebuild_identify_with_rgd_strict(
                    source.data(), source.size(), 0),
                "zero component ID");
  expectFailure(entryevo::rebuild_identify_with_rgd_strict(
                    source.data(), source.size(), kComponent, 65536),
                "output limit above uint16 frame capacity");
  for (std::size_t limit = 0; limit < 6; ++limit) {
    expectFailure(rebuild(source, limit), "output limit below frame header");
  }
  expectFailure(rebuild(source, complete.bytes.size() - 1),
                "capacity exactly one byte too small");
  const IdentifyRebuildResult exact = rebuild(source, complete.bytes.size());
  check(exact.success && exact.bytes == complete.bytes,
        "capacity exactly equal to output size succeeds");
}

void everyTruncatedPrefixFailsClosed() {
  const Bytes source = stockIdentify(true, true);
  check(rebuild(source).success, "truncation fixture is valid");
  for (std::size_t size = 0; size < source.size(); ++size) {
    const IdentifyRebuildResult result =
        entryevo::rebuild_identify_with_rgd_strict(source.data(), size, kComponent);
    expectFailure(result, "truncated Identify prefix " + std::to_string(size));
  }
}

}  // namespace

int main() {
  standardIdentifyIsCopiedAndDeclared();
  missingListsAreCreated();
  groupThirtyMustBeUniqueAndExact();
  malformedListsAreRejected();
  malformedFramesAndTlvsAreRejected();
  argumentsAndCapacityFailClosed();
  everyTruncatedPrefixFailsClosed();
  if (failures != 0) {
    std::cerr << failures << " strict Identify rebuild test(s) failed\n";
    return EXIT_FAILURE;
  }
  std::cout << "All strict Identify rebuild tests passed\n";
  return EXIT_SUCCESS;
}
