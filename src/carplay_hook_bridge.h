#ifndef ENTRYEVO_CARPLAY_HOOK_BRIDGE_H
#define ENTRYEVO_CARPLAY_HOOK_BRIDGE_H

#include <cstdint>

#include "carplay_arm32.h"
#include "guidance_candidate.h"

namespace entryevo {

// Owns the candidate objects for one preloaded factory process. Construction
// happens lazily, never in a C++ global constructor. Proxy IAPs are passed
// through unregistered. A concrete IAP is registered even when its channel is
// not ready yet; the channel is gated again immediately before native Start.
class CarPlayHookBridge {
 public:
  CarPlayHookBridge(F54FrameSink& sink, const NmeArrayAllocator& allocator,
                    std::uint16_t component_id, GuidanceCandidateMode mode,
                    const CarPlayPointerCodec& pointers = CarPlayPointerCodec(),
                    NativeChannelLiveCall channel_live = NativeChannelLiveCall());
  ~CarPlayHookBridge();

  CarPlayHookBridge(const CarPlayHookBridge&) = delete;
  CarPlayHookBridge& operator=(const CarPlayHookBridge&) = delete;

  int adopt_created_iap(void** out, int native_status, bool concrete_start);
  CandidateIdentifyResult outgoing_identify(void* arm32_array);
  CandidateDecodeResult incoming_message(const std::uint8_t* data,
                                         std::size_t size,
                                         std::uint64_t now_ms);

  void set_layout(const F54LayoutDecision& layout);
  void stop();
  bool worker_running() const;

 private:
  NativeSessionManager native_;
  NmeArrayOwnershipAdapter identify_owner_;
  CarPlayNmeArrayAdapter arrays_;
  GuidanceCandidate candidate_;
};

}  // namespace entryevo

#endif
