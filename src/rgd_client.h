#ifndef ENTRYEVO_RGD_CLIENT_H
#define ENTRYEVO_RGD_CLIENT_H

#include <cstddef>
#include <cstdint>
#include <iosfwd>
#include <memory>
#include <string>
#include <vector>

namespace entryevo {

// Host-side decoded values. Raw integer widths are preserved; signedness,
// enum meanings, time bases, distance units and angle units are not inferred.
template <typename T>
struct RgdOptional {
  bool valid = false;
  T value{};
};

struct RgdCapabilities {
  RgdOptional<std::uint16_t> max_current_road_name_length;
  RgdOptional<std::uint16_t> max_destination_name_length;
  RgdOptional<std::uint16_t> max_after_maneuver_road_name_length;
  RgdOptional<std::uint16_t> max_maneuver_description_length;
  RgdOptional<std::uint16_t> max_guidance_maneuver_capacity;
};

struct RgdManeuver {
  std::uint16_t index = 0;
  RgdOptional<std::string> maneuver_description;
  RgdOptional<std::uint8_t> maneuver_type;
  RgdOptional<std::string> after_maneuver_road_name;
  RgdOptional<std::uint32_t> distance_between_maneuver;
  RgdOptional<std::string> distance_between_maneuver_string;
  RgdOptional<std::uint8_t> distance_between_maneuver_units;
  RgdOptional<std::uint8_t> driving_side;
  RgdOptional<std::uint8_t> junction_type;
  std::vector<std::uint16_t> junction_element_angle;
  RgdOptional<std::uint16_t> junction_element_exit_angle;
};

struct RgdUpdate {
  std::vector<std::uint16_t> component_ids;
  RgdOptional<std::uint8_t> route_guidance_state;
  RgdOptional<std::uint8_t> maneuver_state;
  RgdOptional<std::string> current_road_name;
  RgdOptional<std::string> destination_name;
  RgdOptional<std::uint64_t> estimated_time_of_arrival;
  RgdOptional<std::uint64_t> time_remaining_to_destination;
  RgdOptional<std::uint32_t> distance_remaining;
  RgdOptional<std::string> distance_remaining_string;
  RgdOptional<std::uint8_t> distance_remaining_units;
  RgdOptional<std::uint32_t> distance_remaining_to_next_maneuver;
  RgdOptional<std::string> distance_remaining_to_next_maneuver_string;
  RgdOptional<std::uint8_t> distance_remaining_to_next_maneuver_units;
  std::vector<RgdManeuver> route_guidance_maneuver_current_list;
  RgdOptional<std::uint16_t> maneuver_count;
  RgdOptional<bool> visible_in_app;
};

struct RgdManeuverUpdate : RgdManeuver {
  std::vector<std::uint16_t> component_ids;
};

struct RgdComponentEvent {
  std::vector<std::uint16_t> component_ids;
};

enum class RgdMessageType {
  kStart,
  kStop,
  kUpdate,
  kManeuverUpdate,
};

struct RgdRejection {
  RgdMessageType message_type = RgdMessageType::kUpdate;
  std::string reason;
};

using RgdComponentEventPtr = std::shared_ptr<const RgdComponentEvent>;
using RgdUpdatePtr = std::shared_ptr<const RgdUpdate>;
using RgdManeuverUpdatePtr = std::shared_ptr<const RgdManeuverUpdate>;

// Shared ownership lets a sink retain an event after the callback without
// referring to the caller's decoded objects or Cinemo-owned callback memory.
class RgdEventSink {
 public:
  virtual ~RgdEventSink() = default;

  virtual void on_start(RgdComponentEventPtr event) = 0;
  virtual void on_stop(RgdComponentEventPtr event) = 0;
  virtual void on_update(RgdUpdatePtr event) = 0;
  virtual void on_maneuver_update(RgdManeuverUpdatePtr event) = 0;
  virtual void on_rejected(const RgdRejection& rejection) = 0;
};

// Receive/validate/log only. Start and Stop inputs are message-body parameter
// TLVs, not complete iAP2 link frames. This class has no send or HUD methods.
class RgdClient {
 public:
  RgdClient(std::uint16_t component_id,
            const RgdCapabilities& capabilities,
            RgdEventSink& sink);

  bool handle_start_parameters(const std::uint8_t* data, std::size_t size);
  bool handle_stop_parameters(const std::uint8_t* data, std::size_t size);
  bool handle_update(const RgdUpdate& update);
  bool handle_maneuver_update(const RgdManeuverUpdate& update);

 private:
  bool handle_component_parameters(RgdMessageType type,
                                   const std::uint8_t* data,
                                   std::size_t size);
  bool components_match(RgdMessageType type,
                        const std::vector<std::uint16_t>& component_ids);
  bool reject(RgdMessageType type, const std::string& reason);

  std::uint16_t component_id_;
  RgdCapabilities capabilities_;
  RgdEventSink& sink_;
};

// Prints field names and raw values. Strings are escaped for single-line logs;
// numeric values are never converted to metres, seconds or degrees.
class RgdStreamLogger : public RgdEventSink {
 public:
  explicit RgdStreamLogger(std::ostream& output);

  void on_start(RgdComponentEventPtr event) override;
  void on_stop(RgdComponentEventPtr event) override;
  void on_update(RgdUpdatePtr event) override;
  void on_maneuver_update(RgdManeuverUpdatePtr event) override;
  void on_rejected(const RgdRejection& rejection) override;

 private:
  std::ostream& output_;
};

}  // namespace entryevo

#endif
