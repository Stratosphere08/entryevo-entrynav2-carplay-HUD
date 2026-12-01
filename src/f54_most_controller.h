#ifndef ENTRYEVO_F54_MOST_CONTROLLER_H
#define ENTRYEVO_F54_MOST_CONTROLLER_H

#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>

#include "f54_most.h"

namespace entryevo {

enum class F54MostPhase {
  kIdle,
  kLookup,
  kProbe,
  kReady,
  kStopped,
};

// Single-threaded deterministic MOST HUD + 6WB dual-terminal protocol engine.
// Car-verified on 2022 MINI F54 EntryNav2:
//   - Registry lookup (0x02/00 0x0a01) uses Control Channel (channel = 0).
//   - HUDTerminal (0x82/00, and 0x82/02 if present) batches use MOST Packetizer
//     (channel = 2) with op = 6 (StartResultAck) followed by
//     vmostMostPacketizerFlush(host, 0x82, inst, 0x0300, 0).
class F54MostController {
 public:
  explicit F54MostController(VmostTransport& transport);

  bool submit(const F54DisplayFrame& frame);
  void tick(std::uint64_t now_ms);
  void shutdown();

  F54MostPhase phase() const { return phase_; }
  bool drawn() const { return drawn_; }
  bool failed() const { return phase_ == F54MostPhase::kStopped; }
  const F54LayoutDecision& layout() const { return layout_; }
  const F54DisplayFrame& last_frame() const { return last_frame_; }

  bool has_hud() const { return terminals_[0].present; }
  bool has_kombi() const { return terminals_[1].present; }
  std::uint16_t hud_host() const { return terminals_[0].host; }
  std::uint16_t kombi_host() const { return terminals_[1].host; }

 private:
  enum class Batch { kNone, kProbe, kDraw, kClear, kKeepalive };

  struct TerminalState {
    std::uint8_t instance = 0;  // 0x00 = HUD, 0x02 = 6WB KOMBI
    bool present = false;
    std::uint16_t host = 0;
    F54HandleMap handles;
    F54HandleLearner learner;
    F54PictureBox picture_box;
    std::uint16_t canvas_width = 120;
    std::uint16_t canvas_height = 72;
    bool size_measured = false;
    std::uint16_t visible_buffer = 0;
    std::uint16_t next_visible_buffer = 0;
  };

  struct RecentCall {
    RecentCall() = default;
    RecentCall(std::uint8_t inst, const F54MostCall& c, std::uint64_t t)
        : instance(inst), call(c), at(t) {}
    std::uint8_t instance = 0;
    F54MostCall call;
    std::uint64_t at = 0;
  };

  int terminal_slot(std::uint8_t instance) const;
  void on_message(const VmostMessage& message, std::uint64_t now_ms);
  void start_lookup(std::uint64_t now_ms);
  void start_probe(std::uint64_t now_ms);
  void finish_probe();
  bool send_packetizer_batch(const TerminalState& term,
                             const std::vector<F54MostCall>& calls,
                             std::uint64_t now_ms);
  void start_draw(const F54DisplayFrame& frame, std::uint64_t now_ms);
  void start_clear(std::uint64_t now_ms);
  void start_keepalive(std::uint64_t now_ms);
  void finish_batch();
  bool ours(const VmostMessage& message, std::uint64_t now_ms) const;
  void stop();

  VmostTransport& transport_;
  F54MostPhase phase_ = F54MostPhase::kIdle;
  std::uint64_t now_ = 0;
  std::uint64_t lookup_at_ = 0;
  unsigned lookup_tries_ = 0;
  std::uint64_t foreign_until_ = 0;
  std::uint64_t batch_sent_at_ = 0;
  std::uint64_t last_send_at_ = 0;
  bool registry_received_ = false;
  bool shadowed_ = false;
  bool stopped_ = false;

  TerminalState terminals_[2];
  F54LayoutDecision layout_;

  bool have_pending_ = false;
  F54DisplayFrame pending_;
  F54DisplayFrame last_frame_;
  bool drawn_ = false;

  Batch batch_ = Batch::kNone;
  bool batch_ack_ = false;
  bool batch_complete_ = false;
  bool batch_refused_ = false;
  F54DisplayFrame active_frame_;
  unsigned missed_ = 0;
  std::deque<RecentCall> recent_;
};

bool f54_same_guidance(const F54DisplayFrame& a, const F54DisplayFrame& b);

}  // namespace entryevo

#endif
