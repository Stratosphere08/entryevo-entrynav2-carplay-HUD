#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

#include "acquisition_session.h"
#include "guidance_datagram.h"

namespace {

using entryevo::AcquisitionSession;
using entryevo::GuidanceDatagram;
using entryevo::SessionToken;

int failures = 0;

void check(bool condition, const char* name) {
  if (!condition) {
    ++failures;
    std::cerr << "FAIL: " << name << '\n';
  }
}

SessionToken ready(AcquisitionSession* session) {
  const SessionToken token = session->begin_identify();
  check(session->mark_declaration_patched(token), "fixture declaration patched");
  check(session->mark_identify_accepted(token), "fixture Identify accepted");
  check(session->mark_authentication_succeeded(token), "fixture authentication accepted");
  return token;
}

void subscriptionRequiresCompleteCurrentSession() {
  AcquisitionSession session;
  const SessionToken token = session.begin_identify();
  check(token.valid() && session.is_current(token), "new Identify creates current token");
  check(!session.can_subscribe(token) && !session.accepts_data(token),
        "fresh Identify is not ready");
  check(!session.mark_subscribed(token), "premature subscribe rejected");

  session.mark_declaration_patched(token);
  check(!session.can_subscribe(token), "declaration alone is insufficient");
  session.mark_identify_accepted(token);
  check(!session.can_subscribe(token), "missing authentication blocks subscribe");
  session.mark_authentication_succeeded(token);
  check(session.can_subscribe(token) && session.accepts_data(token),
        "all gates permit subscription and data");
  check(session.mark_subscribed(token), "first subscribe succeeds");
  check(!session.mark_subscribed(token) && !session.can_subscribe(token),
        "duplicate subscribe rejected");
}

void reconnectResetsEverythingAndRejectsOldGeneration() {
  AcquisitionSession session;
  const SessionToken old = ready(&session);
  check(session.mark_subscribed(old), "old session subscribed");

  const SessionToken current = session.begin_identify();
  check(current.generation != old.generation, "reconnect advances generation");
  check(!session.accepts_data(current) && !session.can_subscribe(current),
        "reconnect clears accepted auth patched and subscribed state");
  check(!session.accepts_data(old) && !session.mark_subscribed(old) &&
            !session.mark_identify_accepted(old),
        "old generation cannot subscribe or mutate current state");

  session.mark_declaration_patched(current);
  session.mark_identify_accepted(current);
  session.mark_authentication_succeeded(current);
  session.end(old);
  check(session.accepts_data(current), "stale end cannot close current generation");
}

void endedAndEmptyTokensFailClosed() {
  AcquisitionSession session;
  const SessionToken token = ready(&session);
  session.end(token);
  check(!session.accepts_data(token) && !session.can_subscribe(token) &&
            !session.current().valid(),
        "ended session rejects data and subscription");
  check(!session.mark_declaration_patched(token) &&
            !session.mark_authentication_succeeded(token),
        "ended session rejects late events");
  check(!session.accepts_data(SessionToken{}) && !session.can_subscribe(SessionToken{}),
        "zero token rejected");
}

GuidanceDatagram sample() {
  GuidanceDatagram value;
  value.guiding = true;
  value.maneuver_type = 7;
  value.distance_unit = 1;
  value.distance_m = 450;
  value.distance_text = "450 m";
  value.road = "A;B=C% 阿姆斯特丹\n";
  value.roundabout_exit = 2;
  value.lanes = "0:1;推荐=是";
  value.next_maneuver_type = 9;
  return value;
}

void datagramRoundTripEscapesDelimitersAndUnicode() {
  const GuidanceDatagram input = sample();
  const auto encoded = entryevo::encode_guidance_datagram(input, 4096);
  check(encoded.valid && !encoded.truncated, "complete datagram encodes");
  check(encoded.bytes.find("A;B=C%") == std::string::npos &&
            encoded.bytes.find('\n') == std::string::npos,
        "text cannot inject separators or newlines");

  GuidanceDatagram decoded;
  std::string error;
  check(entryevo::decode_guidance_datagram(encoded.bytes, &decoded, &error),
        "encoded datagram decodes");
  check(decoded.guiding == input.guiding &&
            decoded.maneuver_type == input.maneuver_type &&
            decoded.distance_unit == input.distance_unit &&
            decoded.distance_m == input.distance_m &&
            decoded.distance_text == input.distance_text &&
            decoded.road == input.road &&
            decoded.roundabout_exit == input.roundabout_exit &&
            decoded.lanes == input.lanes &&
            decoded.next_maneuver_type == input.next_maneuver_type,
        "round trip preserves every field");
  check(decoded.guiding, "injected G=0 text does not alter guidance state");
}

void longUnicodeIsBoundedAndDecodable() {
  GuidanceDatagram input = sample();
  input.road.clear();
  for (int i = 0; i < 2000; ++i) input.road += "路";
  const auto encoded = entryevo::encode_guidance_datagram(input, 320);
  check(encoded.valid && encoded.truncated && encoded.bytes.size() <= 320,
        "long UTF-8 datagram is bounded and marked truncated");
  GuidanceDatagram decoded;
  check(entryevo::decode_guidance_datagram(encoded.bytes, &decoded),
        "truncated datagram remains structurally valid");
  check(!decoded.road.empty() && decoded.road.size() < input.road.size(),
        "road is shortened without emptying mandatory field");
  check(decoded.distance_text == input.distance_text,
        "mandatory distance survives road truncation");
}

void exactCapacityAndSmallCapacityBehaveDeterministically() {
  const GuidanceDatagram input = sample();
  const auto full = entryevo::encode_guidance_datagram(input, 4096);
  const auto exact = entryevo::encode_guidance_datagram(input, full.bytes.size());
  check(exact.valid && !exact.truncated && exact.bytes == full.bytes,
        "exact capacity is accepted without truncation");
  const auto shortened = entryevo::encode_guidance_datagram(input, full.bytes.size() - 1);
  check(shortened.valid && shortened.truncated &&
            shortened.bytes.size() < full.bytes.size(),
        "one-byte reduction omits an optional field whole");
  GuidanceDatagram decoded;
  check(entryevo::decode_guidance_datagram(shortened.bytes, &decoded),
        "optional truncation never leaves a partial field");

  for (std::size_t capacity : {std::size_t(0), std::size_t(5), std::size_t(15)}) {
    const auto tiny = entryevo::encode_guidance_datagram(input, capacity);
    check(!tiny.valid && tiny.bytes.empty(), "tiny mandatory buffer fails closed");
  }
}

void invalidUtf8AndDistanceAreRejected() {
  GuidanceDatagram input = sample();
  input.road = std::string("bad\xc0\xaf", 5);
  check(!entryevo::encode_guidance_datagram(input, 320).valid,
        "overlong UTF-8 road rejected");
  input = sample();
  input.distance_text = std::string("4\xed\xa0\x80", 4);
  check(!entryevo::encode_guidance_datagram(input, 320).valid,
        "UTF-8 surrogate in distance rejected");
  input = sample();
  input.lanes = std::string("x\xf4\x90\x80\x80", 5);
  check(!entryevo::encode_guidance_datagram(input, 320).valid,
        "out-of-range UTF-8 lanes rejected even when optional");
  input = sample();
  input.distance_m = -1;
  check(!entryevo::encode_guidance_datagram(input, 320).valid,
        "negative distance rejected");
  input = sample();
  input.maneuver_type = -1;
  check(!entryevo::encode_guidance_datagram(input, 320).valid,
        "negative maneuver type rejected by encoder");
  input = sample();
  input.distance_unit = 256;
  check(!entryevo::encode_guidance_datagram(input, 320).valid,
        "out-of-range distance unit rejected by encoder");
  input = sample();
  input.roundabout_exit = -1;
  check(!entryevo::encode_guidance_datagram(input, 320).valid,
        "negative roundabout exit rejected by encoder");
  input = sample();
  input.next_maneuver_type = -2;
  check(!entryevo::encode_guidance_datagram(input, 320).valid,
        "invalid next maneuver sentinel rejected by encoder");
}

void malformedDatagramsAreRejected() {
  const std::vector<std::string> malformed = {
      "",
      "G=1;T=1;U=1;M=1;D=1",
      "G=1;G=1;T=1;U=1;M=1;D=1;R=x",
      "G=1;T=1;U=1;M=1;D=1;R=x;X=2",
      "G=1;T=1;U=1;M=1;D=1;R=%C0%AF",
      "G=1;T=1;U=1;M=1;D=1;R=%A",
      "G=1;T=1;U=1;M=-1;D=1;R=x",
      "G=1;T=1;U=1;M=1x;D=1;R=x",
      "G=1;T=1;U=1;M=+1;D=1;R=x",
      "G=1;T=1;U=1;M= 1;D=1;R=x",
      "G=1;T=1;U=1;M=1;D=1;R=x;",
      "G=1;T=1;U=1;M=1;D=1;R=\xe9",
      "G=1;T=1;U=1;M=1;D=1;R=x=y",
  };
  for (const auto& bytes : malformed) {
    GuidanceDatagram decoded;
    check(!entryevo::decode_guidance_datagram(bytes, &decoded),
          "malformed datagram rejected");
  }
  check(!entryevo::decode_guidance_datagram("G=1", nullptr),
        "null decoder output rejected");
}

}  // namespace

int main() {
  subscriptionRequiresCompleteCurrentSession();
  reconnectResetsEverythingAndRejectsOldGeneration();
  endedAndEmptyTokensFailClosed();
  datagramRoundTripEscapesDelimitersAndUnicode();
  longUnicodeIsBoundedAndDecodable();
  exactCapacityAndSmallCapacityBehaveDeterministically();
  invalidUtf8AndDistanceAreRejected();
  malformedDatagramsAreRejected();
  if (failures != 0) {
    std::cerr << failures << " acquisition safety test(s) failed\n";
    return EXIT_FAILURE;
  }
  std::cout << "All acquisition session and datagram safety tests passed\n";
  return EXIT_SUCCESS;
}
