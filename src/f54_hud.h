#ifndef ENTRYEVO_F54_HUD_H
#define ENTRYEVO_F54_HUD_H

#include <cstdint>
#include <string>

#include "acquisition_session.h"
#include "guidance_model.h"

namespace entryevo {

enum class F54HudProfile {
  kUnknown,
  kMiniF54,
  kGenericFseries,
};

struct F54HandleMap {
  std::uint16_t frame = 0;
  std::uint16_t street = 0;
  std::uint16_t distance = 0;
  std::uint16_t unit = 0;
  std::uint16_t picture_a = 0;
  std::uint16_t picture_b = 0;
  std::uint16_t bar = 0;

  bool complete() const;
};

struct F54PictureBox {
  F54PictureBox() = default;
  F54PictureBox(std::uint16_t left, std::uint16_t top,
                std::uint16_t right, std::uint16_t bottom)
      : x0(left), y0(top), x1(right), y1(bottom) {}

  std::uint16_t x0 = 0;
  std::uint16_t y0 = 0;
  std::uint16_t x1 = 0;
  std::uint16_t y1 = 0;
};

struct F54LayoutDecision {
  F54HudProfile profile = F54HudProfile::kUnknown;
  F54HandleMap handles;
  F54PictureBox picture_box;
  bool output_enabled = false;
  std::string reason;
};

// The object family selects the logical drawing domain recovered from apnnavc.
// A missing second picture means single-icon output, not an incomplete layout.
F54LayoutDecision identify_f54_layout(const F54HandleMap& handles);

enum class F54FrameKind {
  kGuidance,
  kClear,
};

// Transport-neutral frame consumed by either loopback forwarding or MOST.
struct F54DisplayFrame {
  F54FrameKind kind = F54FrameKind::kClear;
  SessionGeneration generation = 0;
  std::uint8_t terminal = 0x82;
  std::uint8_t instance = 0;
  F54HandleMap handles;
  F54PictureBox picture_box;
  GuidanceUpdate guidance;
};

class F54FrameSink {
 public:
  virtual ~F54FrameSink() = default;
  virtual bool emit(const F54DisplayFrame& frame) = 0;
};

// Session/OEM/layout gate in front of a frame sink. Stale data cannot draw, and
// only the generation that drew can clear its own output.
class F54GuidanceOutput {
 public:
  F54GuidanceOutput(F54FrameSink& sink, std::uint8_t terminal_instance = 0);

  void set_layout(const F54LayoutDecision& layout);
  void set_oem_navigation_active(bool active);
  bool update(const SessionToken& token,
              const AcquisitionSession& session,
              const GuidanceView& view);
  bool clear(const SessionToken& token);
  bool owns_output() const { return drawn_; }

 private:
  bool clear_owned();
  F54DisplayFrame base_frame(F54FrameKind kind, SessionGeneration generation) const;

  F54FrameSink& sink_;
  std::uint8_t terminal_instance_;
  F54LayoutDecision layout_;
  bool oem_navigation_active_ = false;
  bool drawn_ = false;
  SessionGeneration drawn_generation_ = 0;
};

}  // namespace entryevo

#endif
