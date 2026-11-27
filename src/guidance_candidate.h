#ifndef ENTRYEVO_GUIDANCE_CANDIDATE_H
#define ENTRYEVO_GUIDANCE_CANDIDATE_H

#include <cstddef>
#include <cstdint>
#include <mutex>

#include "f54_hud.h"
#include "joinable_native_worker.h"
#include "native_session_manager.h"
#include "native_subscription_pump.h"
#include "nme_array_owner.h"
#include "rgd_guidance_adapter.h"

namespace entryevo {

enum class GuidanceCandidateMode {
  kObserveOnly,  // default: no declaration, Start or output
  kDeclareOnly,
  kReceiveOnly,  // declaration + native Start; no HUD frame
  kHudOutput,    // additionally requires a validated F54 layout and sink
};

struct CandidateIdentifyResult {
  SessionToken native_session;
  SessionToken guidance_session;
  NmeArrayReplaceResult replacement;
  bool declaration_ready = false;
};

struct CandidateDecodeResult {
  std::uint16_t message_id = 0;
  bool recognized = false;
  RgdAdapterOutcome guidance;
  bool output_accepted = false;
  // Sanitized validation fields; road text and raw messages stay out of logs.
  std::uint32_t maneuver_type = 0;
  std::uint32_t distance_m = 0;
  std::uint32_t display_distance_unit = 0;
  std::string distance_text;
  std::size_t road_bytes = 0;
};

// Minimal offline candidate core. Real symbol interposition, ARM32 array views,
// Cinemo vtables and MOST transport are intentionally outside this class.
// Configuration is fixed before start(); Decode/Identify state is serialized,
// while the native subscription worker uses the thread-safe session manager.
class GuidanceCandidate {
 public:
  GuidanceCandidate(NativeSessionManager& native,
                    const NmeArrayOwnershipAdapter& identify,
                    F54FrameSink& sink, std::uint16_t component_id,
                    GuidanceCandidateMode mode = GuidanceCandidateMode::kObserveOnly);
  ~GuidanceCandidate();

  GuidanceCandidate(const GuidanceCandidate&) = delete;
  GuidanceCandidate& operator=(const GuidanceCandidate&) = delete;

  bool valid() const;
  int create_iap(void** out, const NativeCreateIapCall& native_create);

  // Input is the already encoded message-body NmeArray semantic view. The
  // original native encoder has already returned. No link-layer splice occurs.
  CandidateIdentifyResult outgoing_identify(NativeByteArray* array);

  // Input is one exact 0x40 0x40 iAP2 session message body, not a link frame.
  CandidateDecodeResult incoming_message(const std::uint8_t* data,
                                         std::size_t size,
                                         std::uint64_t now_ms);

  NativeSubscriptionOutcome subscription_tick(std::uint64_t now_ms);

  void set_layout(const F54LayoutDecision& layout);
  void set_oem_navigation_active(bool active);

  bool start_worker();
  void stop();
  bool worker_running() const;

 private:
  void clear_guidance_locked();
  void clear_and_end_locked();

  NativeSessionManager& native_;
  const NmeArrayOwnershipAdapter& identify_;
  std::uint16_t component_id_;
  GuidanceCandidateMode mode_;
  RgdGuidanceAdapter guidance_;
  F54GuidanceOutput output_;
  NativeSubscriptionPump pump_;
  JoinableNativeWorker worker_;

  std::mutex mutex_;
  SessionToken native_token_;
  SessionToken guidance_token_;
};

}  // namespace entryevo

#endif
