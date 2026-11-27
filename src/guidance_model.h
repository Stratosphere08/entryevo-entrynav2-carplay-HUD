#ifndef ENTRYEVO_GUIDANCE_MODEL_H
#define ENTRYEVO_GUIDANCE_MODEL_H

#include <cstdint>
#include <string>

namespace entryevo {

enum class RouteState {
  kIdle,
  kActive,
  kLoading,
  kLocating,
  kEnded,
};

struct GuidanceUpdate {
  std::uint64_t at_ms = 0;
  RouteState state = RouteState::kIdle;
  bool has_maneuver = false;
  std::uint32_t maneuver_index = 0;
  std::uint32_t maneuver_type = 0;
  std::uint32_t distance_m = 0;
  std::string distance_text;
  // 1 = whole metres, 3 = kilometres in tenths; zero = unspecified.
  std::uint32_t display_distance_unit = 0;
  std::string road;
  bool left_hand_traffic = false;
  std::uint32_t roundabout_exit = 0;
  bool has_next_maneuver = false;
  std::uint32_t next_maneuver_type = 0;
  std::string lanes;
  std::uint32_t step_length_m = 0;
  std::uint8_t junction_type = 0;
  std::int16_t exit_angle = 1000;
  std::string junction_angles;
};

struct GuidanceView {
  bool visible = false;
  bool holding = false;
  GuidanceUpdate maneuver;
};

// Protocol-neutral presentation state. Short guidance gaps survive reroutes,
// while an explicit route end clears immediately. Times are monotonic.
class GuidanceModel {
 public:
  explicit GuidanceModel(std::uint32_t grace_ms = 1500);

  void update(const GuidanceUpdate& update);
  GuidanceView view(std::uint64_t now_ms) const;
  void clear();

 private:
  std::uint32_t grace_ms_;
  bool has_maneuver_ = false;
  bool awaiting_maneuver_ = false;
  RouteState state_ = RouteState::kIdle;
  std::uint64_t last_maneuver_ms_ = 0;
  GuidanceUpdate maneuver_;
};

}  // namespace entryevo

#endif
