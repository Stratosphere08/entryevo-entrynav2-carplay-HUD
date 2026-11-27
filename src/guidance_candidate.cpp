// Acquisition and F54 output architecture reference:
// Required Notice: Copyright (c) 2026 nivanikov - EntryNav2 CarPlay Cluster
// F54 HUDTerminal protocol knowledge also references the fixed NBT Evo project.

#include "guidance_candidate.h"

#include <chrono>
#include <utility>

namespace entryevo {
namespace {

std::uint16_t be16(const std::uint8_t* p) {
  return static_cast<std::uint16_t>((static_cast<std::uint16_t>(p[0]) << 8U) | p[1]);
}

std::uint64_t monotonic_ms() {
  return static_cast<std::uint64_t>(
      std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::steady_clock::now().time_since_epoch()).count());
}

bool active_mode(GuidanceCandidateMode mode) {
  return mode == GuidanceCandidateMode::kReceiveOnly ||
         mode == GuidanceCandidateMode::kHudOutput;
}

}  // namespace

GuidanceCandidate::GuidanceCandidate(NativeSessionManager& native,
                                     const NmeArrayOwnershipAdapter& identify,
                                     F54FrameSink& sink,
                                     std::uint16_t component_id,
                                     GuidanceCandidateMode mode)
    : native_(native),
      identify_(identify),
      component_id_(component_id),
      mode_(mode),
      output_(sink),
      pump_([this] { return native_.acquire_start_lease(); }, component_id, 1000),
      worker_([this] {
        subscription_tick(monotonic_ms());
        return NativeTickAction::kContinue;
      }) {}

GuidanceCandidate::~GuidanceCandidate() { stop(); }

bool GuidanceCandidate::valid() const {
  return pump_.valid() && mode_ >= GuidanceCandidateMode::kObserveOnly &&
         mode_ <= GuidanceCandidateMode::kHudOutput;
}

int GuidanceCandidate::create_iap(void** out,
                                  const NativeCreateIapCall& native_create) {
  const int status = native_.create_iap(out, native_create);
  if (status == 0 && out != nullptr && *out != nullptr) {
    std::lock_guard<std::mutex> lock(mutex_);
    // NativeSessionManager has already retired the previous native object.
    // Only the display/parser generation is cleared here; calling end() with
    // the old token could never be a valid substitute for that replacement.
    clear_guidance_locked();
    native_token_ = SessionToken();
  }
  return status;
}

CandidateIdentifyResult GuidanceCandidate::outgoing_identify(
    NativeByteArray* array) {
  std::lock_guard<std::mutex> lock(mutex_);
  // A repeated Identify starts a new generation on the same live IAP object.
  // It must not release that object or invalidate the newly registered native
  // session. A later begin_identify() invalidates old Start leases by itself.
  clear_guidance_locked();

  CandidateIdentifyResult result;
  result.native_session = native_.begin_identify();
  if (!result.native_session.valid()) {
    result.replacement.error = "no live native IAP session; source left untouched";
    return result;
  }
  result.guidance_session = guidance_.begin_identify();
  native_token_ = result.native_session;
  guidance_token_ = result.guidance_session;
  if (mode_ == GuidanceCandidateMode::kObserveOnly) {
    result.replacement.status = NmeArrayReplaceStatus::kAlreadyDeclared;
    result.replacement.error = "observe-only: source left untouched";
    return result;
  }

  result.replacement = identify_.replace_identify(array, component_id_);
  result.declaration_ready =
      result.replacement.status != NmeArrayReplaceStatus::kRejected &&
      native_.mark_declaration_patched(native_token_) &&
      guidance_.session().mark_declaration_patched(guidance_token_);
  return result;
}

CandidateDecodeResult GuidanceCandidate::incoming_message(
    const std::uint8_t* data, std::size_t size, std::uint64_t now_ms) {
  CandidateDecodeResult result;
  if (data == nullptr || size < 6 || size > 65535 || data[0] != 0x40 ||
      data[1] != 0x40 || be16(data + 2) != size) {
    result.guidance = RgdAdapterOutcome(RgdAdapterStatus::kRejected,
                                        "invalid exact session message body");
    return result;
  }
  result.message_id = be16(data + 4);
  const std::uint8_t* payload = data + 6;
  const std::size_t payload_size = size - 6;

  std::lock_guard<std::mutex> lock(mutex_);
  if (!native_token_.valid() || !guidance_token_.valid()) {
    result.guidance = RgdAdapterOutcome(RgdAdapterStatus::kIgnored,
                                        "no current Identify generation");
    return result;
  }

  switch (result.message_id) {
    case 0x1d02:
      result.recognized = true;
      if (!native_.mark_identify_accepted(native_token_) ||
          !guidance_.session().mark_identify_accepted(guidance_token_)) {
        result.guidance = RgdAdapterOutcome(RgdAdapterStatus::kIgnored,
                                            "stale Identify acceptance");
      } else {
        result.guidance = RgdAdapterOutcome(RgdAdapterStatus::kApplied,
                                            "Identify accepted");
      }
      break;
    case 0x1d03:
      result.recognized = true;
      clear_and_end_locked();
      result.guidance = RgdAdapterOutcome(RgdAdapterStatus::kApplied,
                                          "Identify rejected; session ended");
      break;
    case 0xaa05:
      result.recognized = true;
      if (!native_.mark_authentication_succeeded(native_token_) ||
          !guidance_.session().mark_authentication_succeeded(guidance_token_)) {
        result.guidance = RgdAdapterOutcome(RgdAdapterStatus::kIgnored,
                                            "stale authentication success");
      } else {
        result.guidance = RgdAdapterOutcome(RgdAdapterStatus::kApplied,
                                            "authentication succeeded");
      }
      break;
    case 0x5201:
      result.recognized = true;
      if (active_mode(mode_)) {
        result.guidance = guidance_.handle_update(guidance_token_, payload,
                                                  payload_size, now_ms);
      } else {
        result.guidance = RgdAdapterOutcome(RgdAdapterStatus::kIgnored,
                                            "RGD receive is disabled");
      }
      break;
    case 0x5202:
      result.recognized = true;
      if (active_mode(mode_)) {
        result.guidance = guidance_.handle_maneuver(guidance_token_, payload,
                                                    payload_size, now_ms);
      } else {
        result.guidance = RgdAdapterOutcome(RgdAdapterStatus::kIgnored,
                                            "RGD receive is disabled");
      }
      break;
    case 0x5204:
      result.recognized = true;
      if (active_mode(mode_)) {
        result.guidance = guidance_.handle_lane(guidance_token_, payload,
                                                payload_size, now_ms);
      } else {
        result.guidance = RgdAdapterOutcome(RgdAdapterStatus::kIgnored,
                                            "RGD receive is disabled");
      }
      break;
    default:
      result.guidance = RgdAdapterOutcome(RgdAdapterStatus::kIgnored,
                                          "unrelated message");
      return result;
  }

  if (result.message_id == 0x5201 || result.message_id == 0x5202 ||
      result.message_id == 0x5204) {
    const GuidanceView view = guidance_.view(now_ms);
    result.maneuver_type = view.maneuver.maneuver_type;
    result.distance_m = view.maneuver.distance_m;
    result.display_distance_unit = view.maneuver.display_distance_unit;
    result.distance_text = view.maneuver.distance_text;
    result.road_bytes = view.maneuver.road.size();
  }
  if (mode_ == GuidanceCandidateMode::kHudOutput &&
      (result.message_id == 0x5201 || result.message_id == 0x5202 ||
       result.message_id == 0x5204)) {
    result.output_accepted = output_.update(guidance_token_, guidance_.session(),
                                            guidance_.view(now_ms));
  }
  return result;
}

NativeSubscriptionOutcome GuidanceCandidate::subscription_tick(
    std::uint64_t now_ms) {
  if (!active_mode(mode_)) {
    NativeSubscriptionOutcome outcome;
    outcome.event = NativeSubscriptionEvent::kRejected;
    return outcome;
  }
  return pump_.tick(now_ms);
}

void GuidanceCandidate::set_layout(const F54LayoutDecision& layout) {
  std::lock_guard<std::mutex> lock(mutex_);
  output_.set_layout(layout);
}

void GuidanceCandidate::set_oem_navigation_active(bool active) {
  std::lock_guard<std::mutex> lock(mutex_);
  output_.set_oem_navigation_active(active);
}

bool GuidanceCandidate::start_worker() {
  return valid() && active_mode(mode_) && !native_.snapshot().torn_down &&
         worker_.start(std::chrono::milliseconds(100));
}

void GuidanceCandidate::stop() {
  worker_.request_stop();
  worker_.join();
  native_.teardown();
  std::lock_guard<std::mutex> lock(mutex_);
  clear_and_end_locked();
}

bool GuidanceCandidate::worker_running() const {
  return worker_.snapshot().running;
}

void GuidanceCandidate::clear_guidance_locked() {
  if (guidance_token_.valid()) {
    output_.clear(guidance_token_);
    guidance_.end(guidance_token_);
  }
  guidance_token_ = SessionToken();
}

void GuidanceCandidate::clear_and_end_locked() {
  if (native_token_.valid()) {
    native_.end(native_token_);
  }
  native_token_ = SessionToken();
  clear_guidance_locked();
}

}  // namespace entryevo
