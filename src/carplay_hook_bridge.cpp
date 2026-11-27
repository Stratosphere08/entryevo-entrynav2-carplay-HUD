// Required Notice: Copyright (c) 2026 nivanikov - EntryNav2 CarPlay Cluster
// Concrete IAP filtering and process-local ownership integration are new.

#include "carplay_hook_bridge.h"

#include <utility>

namespace entryevo {

CarPlayHookBridge::CarPlayHookBridge(
    F54FrameSink& sink, const NmeArrayAllocator& allocator,
    std::uint16_t component_id, GuidanceCandidateMode mode,
    const CarPlayPointerCodec& pointers, NativeChannelLiveCall channel_live)
    : native_([](void* iap, std::uint16_t id) {
        return carplay_start_route_guidance(iap, id);
      }, NativeReleaseIapCall(), std::move(channel_live)),
      identify_owner_(allocator),
      arrays_(identify_owner_, pointers),
      candidate_(native_, identify_owner_, sink, component_id, mode) {}

CarPlayHookBridge::~CarPlayHookBridge() { stop(); }

int CarPlayHookBridge::adopt_created_iap(void** out, int native_status,
                                         bool concrete_start) {
  if (native_status != 0 || out == nullptr || *out == nullptr ||
      !concrete_start) {
    return native_status;
  }
  void* const created = *out;
  const int result = candidate_.create_iap(
      out, [created](void** adopted) -> int {
        if (adopted != nullptr) {
          *adopted = created;
        }
        return 0;
      });
  if (result == 0) {
    // Observe/declare modes never start the native Start worker. Receive/HUD
    // modes use the candidate's own joinable worker and generation leases.
    candidate_.start_worker();
  }
  return result;
}

CandidateIdentifyResult CarPlayHookBridge::outgoing_identify(
    void* arm32_array) {
  NativeByteArray view;
  if (!arrays_.read(arm32_array, &view) || view.count < 6 ||
      view.data[0] != 0x40 || view.data[1] != 0x40 ||
      view.data[4] != 0x1d || view.data[5] != 0x01) {
    CandidateIdentifyResult result;
    result.replacement.error = "not a valid outgoing Identify body";
    return result;
  }
  const CandidateIdentifyResult result = candidate_.outgoing_identify(&view);
  if (result.replacement.changed() && !arrays_.commit(arm32_array, view)) {
    CandidateIdentifyResult failed = result;
    failed.replacement.status = NmeArrayReplaceStatus::kRejected;
    failed.replacement.error = "ARM32 replacement commit failed";
    failed.declaration_ready = false;
    return failed;
  }
  return result;
}

CandidateDecodeResult CarPlayHookBridge::incoming_message(
    const std::uint8_t* data, std::size_t size, std::uint64_t now_ms) {
  return candidate_.incoming_message(data, size, now_ms);
}

void CarPlayHookBridge::set_layout(const F54LayoutDecision& layout) {
  candidate_.set_layout(layout);
}

void CarPlayHookBridge::stop() { candidate_.stop(); }

bool CarPlayHookBridge::worker_running() const {
  return candidate_.worker_running();
}

}  // namespace entryevo
