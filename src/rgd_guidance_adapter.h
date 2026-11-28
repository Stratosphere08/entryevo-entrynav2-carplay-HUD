#ifndef ENTRYEVO_RGD_GUIDANCE_ADAPTER_H
#define ENTRYEVO_RGD_GUIDANCE_ADAPTER_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

#include "acquisition_session.h"
#include "guidance_model.h"

namespace entryevo {

enum class RgdAdapterStatus {
  kApplied,
  kIgnored,
  kRejected,
};

struct RgdAdapterOutcome {
  RgdAdapterOutcome() = default;
  RgdAdapterOutcome(RgdAdapterStatus result, const std::string& message)
      : status(result), reason(message) {}

  RgdAdapterStatus status = RgdAdapterStatus::kRejected;
  std::string reason;

  bool applied() const { return status == RgdAdapterStatus::kApplied; }
};

// Session-scoped adapter around the fixed upstream iap2_rgd parser. Inputs are
// 0x5201/0x5202 parameter payloads, not complete iAP2 session frames. The
// adapter validates complete TLV boundaries and text before calling the parser.
class RgdGuidanceAdapter {
 public:
  RgdGuidanceAdapter();

  SessionToken begin_identify();
  void end(const SessionToken& token);

  RgdAdapterOutcome handle_update(const SessionToken& token,
                                  const std::uint8_t* payload,
                                  std::size_t size,
                                  std::uint64_t now_ms);
  RgdAdapterOutcome handle_maneuver(const SessionToken& token,
                                    const std::uint8_t* payload,
                                    std::size_t size,
                                    std::uint64_t now_ms);
  RgdAdapterOutcome handle_lane(const SessionToken& token,
                                const std::uint8_t* payload,
                                std::size_t size,
                                std::uint64_t now_ms);

  GuidanceView view(std::uint64_t now_ms) const { return model_.view(now_ms); }
  const AcquisitionSession& session() const { return session_; }
  AcquisitionSession& session() { return session_; }

 private:
  struct ManeuverEntry {
    bool used = false;
    std::uint16_t index = 0;
    std::uint8_t apple_type = 0;
    std::uint8_t driving_side = 0;
    std::uint32_t step_length_m = 0;
    std::uint8_t junction_type = 0;
    std::int16_t exit_angle = 1000;
    std::string junction_angles;
    std::string description;
    std::string after_road;
    std::string exit_info;
  };

  struct LaneEntry {
    bool used = false;
    std::uint16_t index = 0;
    std::string encoded;
  };

  void reset_route();
  RgdAdapterOutcome render_current(std::uint64_t now_ms);
  const ManeuverEntry* find_maneuver(std::uint16_t index) const;
  const LaneEntry* find_lane(std::uint16_t index) const;

  AcquisitionSession session_;
  GuidanceModel model_;
  std::array<ManeuverEntry, 32> maneuvers_;
  std::array<LaneEntry, 8> lanes_;

  bool have_update_ = false;
  bool has_route_state_ = false;
  std::uint8_t current_route_state_ = 0;
  std::uint16_t current_index_ = 0;
  std::uint32_t current_distance_m_ = 0;
  std::string current_road_;
  bool has_lane_index_ = false;
  bool lane_showing_ = false;
  std::uint16_t current_lane_index_ = 0;
};

}  // namespace entryevo

#endif
