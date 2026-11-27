// HUD object-family and drawing-area semantics recovered from this vehicle's
// apnnavc. The earlier reference-project C04/layout heuristic is intentionally
// absent: EntryEvo reuses named HUDTerminal objects instead.
// Required Notice: Copyright 2026 nbtevo-carplay-advanced contributors
// Required Notice: Copyright (c) 2026 Jiraiya43

#include "f54_hud.h"

#include <array>

namespace entryevo {
namespace {

bool same_handles(const F54HandleMap& a, const F54HandleMap& b) {
  return a.frame == b.frame && a.street == b.street &&
         a.distance == b.distance && a.unit == b.unit &&
         a.picture_a == b.picture_a && a.picture_b == b.picture_b &&
         a.bar == b.bar;
}

bool same_box(const F54PictureBox& a, const F54PictureBox& b) {
  return a.x0 == b.x0 && a.y0 == b.y0 && a.x1 == b.x1 && a.y1 == b.y1;
}

}  // namespace

bool F54HandleMap::complete() const {
  const std::array<std::uint16_t, 5> required = {
      frame, street, distance, unit, picture_a,
  };
  for (std::uint16_t value : required) {
    if (value == 0) return false;
  }
  for (std::size_t i = 0; i < required.size(); ++i) {
    for (std::size_t j = i + 1; j < required.size(); ++j) {
      if (required[i] == required[j]) return false;
    }
    if (picture_b != 0 && picture_b == required[i]) return false;
    if (bar != 0 && bar == required[i]) return false;
  }
  return picture_b == 0 || bar == 0 || picture_b != bar;
}

F54LayoutDecision identify_f54_layout(const F54HandleMap& handles) {
  F54LayoutDecision decision;
  decision.handles = handles;
  if (!handles.complete()) {
    decision.reason = "incomplete or duplicate HUD handles";
    return decision;
  }

  decision.profile = F54HudProfile::kMiniF54;
  if (handles.picture_b == 0) {
    // OEM single-icon logical drawing domain: offset (30,0), size 116x58.
    decision.picture_box = F54PictureBox{30, 0, 145, 57};
    decision.reason = "OEM single-icon objects and 116x58 drawing domain";
  } else {
    // OEM dual-icon logical drawing domain: offset (30,10), size 116x58.
    decision.picture_box = F54PictureBox{30, 10, 145, 67};
    decision.reason = "OEM dual-icon objects and 116x58 drawing domain";
  }
  decision.output_enabled = true;
  return decision;
}

F54GuidanceOutput::F54GuidanceOutput(F54FrameSink& sink,
                                     std::uint8_t terminal_instance)
    : sink_(sink), terminal_instance_(terminal_instance) {}

void F54GuidanceOutput::set_layout(const F54LayoutDecision& layout) {
  if (layout_.profile == layout.profile &&
      same_handles(layout_.handles, layout.handles) &&
      same_box(layout_.picture_box, layout.picture_box) &&
      layout_.output_enabled == layout.output_enabled &&
      layout_.reason == layout.reason) {
    return;
  }
  if (drawn_ && !clear_owned()) return;
  layout_ = layout;
}

void F54GuidanceOutput::set_oem_navigation_active(bool active) {
  oem_navigation_active_ = active;
  if (active && drawn_) clear_owned();
}

bool F54GuidanceOutput::update(const SessionToken& token,
                               const AcquisitionSession& session,
                               const GuidanceView& view) {
  if (!session.accepts_data(token)) return false;
  if (!view.visible) return clear(token);
  if (oem_navigation_active_ || !layout_.output_enabled) return false;

  F54DisplayFrame frame = base_frame(F54FrameKind::kGuidance, token.generation);
  frame.guidance = view.maneuver;
  if (!sink_.emit(frame)) return false;
  drawn_ = true;
  drawn_generation_ = token.generation;
  return true;
}

bool F54GuidanceOutput::clear(const SessionToken& token) {
  if (!drawn_) return true;
  if (drawn_generation_ != token.generation) return false;
  return clear_owned();
}

bool F54GuidanceOutput::clear_owned() {
  if (!drawn_) return true;
  const F54DisplayFrame frame =
      base_frame(F54FrameKind::kClear, drawn_generation_);
  if (!sink_.emit(frame)) return false;
  drawn_ = false;
  drawn_generation_ = 0;
  return true;
}

F54DisplayFrame F54GuidanceOutput::base_frame(
    F54FrameKind kind, SessionGeneration generation) const {
  F54DisplayFrame frame;
  frame.kind = kind;
  frame.generation = generation;
  frame.instance = terminal_instance_;
  frame.handles = layout_.handles;
  frame.picture_box = layout_.picture_box;
  return frame;
}

}  // namespace entryevo
