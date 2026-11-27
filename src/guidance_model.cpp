#include "guidance_model.h"

namespace entryevo {

GuidanceModel::GuidanceModel(std::uint32_t grace_ms) : grace_ms_(grace_ms) {}

void GuidanceModel::update(const GuidanceUpdate& update) {
  if (update.state == RouteState::kIdle || update.state == RouteState::kEnded) {
    clear();
    return;
  }

  state_ = update.state;
  if (update.state == RouteState::kLoading || update.state == RouteState::kLocating) {
    return;
  }

  if (!update.has_maneuver) {
    awaiting_maneuver_ = true;
    return;
  }

  maneuver_ = update;
  has_maneuver_ = true;
  awaiting_maneuver_ = false;
  last_maneuver_ms_ = update.at_ms;
}

GuidanceView GuidanceModel::view(std::uint64_t now_ms) const {
  GuidanceView result;
  if (!has_maneuver_ || state_ == RouteState::kIdle || state_ == RouteState::kEnded) {
    return result;
  }

  result.maneuver = maneuver_;
  if (state_ == RouteState::kLoading || state_ == RouteState::kLocating) {
    result.visible = true;
    result.holding = true;
    return result;
  }

  const std::uint64_t elapsed = now_ms >= last_maneuver_ms_ ? now_ms - last_maneuver_ms_ : 0;
  if (elapsed > grace_ms_) {
    return GuidanceView{};
  }
  result.visible = true;
  result.holding = awaiting_maneuver_;
  return result;
}

void GuidanceModel::clear() {
  has_maneuver_ = false;
  awaiting_maneuver_ = false;
  state_ = RouteState::kIdle;
  last_maneuver_ms_ = 0;
  maneuver_ = GuidanceUpdate{};
}

}  // namespace entryevo
