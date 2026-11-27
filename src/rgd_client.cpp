#include "rgd_client.h"

#include <algorithm>
#include <iomanip>
#include <ostream>
#include <sstream>

namespace entryevo {
namespace {

const char* message_name(RgdMessageType type) {
  switch (type) {
    case RgdMessageType::kStart:
      return "Start";
    case RgdMessageType::kStop:
      return "Stop";
    case RgdMessageType::kUpdate:
      return "Update";
    case RgdMessageType::kManeuverUpdate:
      return "ManeuverUpdate";
  }
  return "Unknown";
}

std::string escaped(const std::string& input) {
  std::ostringstream output;
  output << '"';
  for (unsigned char byte : input) {
    switch (byte) {
      case '\\':
        output << "\\\\";
        break;
      case '"':
        output << "\\\"";
        break;
      case '\n':
        output << "\\n";
        break;
      case '\r':
        output << "\\r";
        break;
      case '\t':
        output << "\\t";
        break;
      default:
        if (byte < 0x20U || byte == 0x7fU) {
          output << "\\x" << std::hex << std::setw(2) << std::setfill('0')
                 << static_cast<unsigned int>(byte) << std::dec;
        } else {
          output << static_cast<char>(byte);
        }
        break;
    }
  }
  output << '"';
  return output.str();
}

bool exceeds_capacity(const RgdOptional<std::string>& value,
                      const RgdOptional<std::uint16_t>& capacity) {
  return value.valid && capacity.valid &&
         value.value.size() > static_cast<std::size_t>(capacity.value);
}

std::string capacity_reason(const char* field,
                            std::size_t actual,
                            std::uint16_t declared) {
  std::ostringstream reason;
  reason << field << " byte/item count " << actual
         << " exceeds declared capacity " << declared;
  return reason.str();
}

void print_components(std::ostream& output,
                      const std::vector<std::uint16_t>& component_ids) {
  output << "componentID=[";
  for (std::size_t i = 0; i < component_ids.size(); ++i) {
    if (i != 0) {
      output << ',';
    }
    output << component_ids[i];
  }
  output << ']';
}

template <typename T>
void print_optional(std::ostream& output,
                    const char* name,
                    const RgdOptional<T>& value) {
  output << "  " << name << '=';
  if (value.valid) {
    output << value.value;
  } else {
    output << "<absent>";
  }
  output << '\n';
}

void print_optional(std::ostream& output,
                    const char* name,
                    const RgdOptional<std::uint8_t>& value) {
  output << "  " << name << '=';
  if (value.valid) {
    output << static_cast<unsigned int>(value.value);
  } else {
    output << "<absent>";
  }
  output << '\n';
}

void print_optional(std::ostream& output,
                    const char* name,
                    const RgdOptional<bool>& value) {
  output << "  " << name << '=';
  if (value.valid) {
    output << (value.value ? 1 : 0);
  } else {
    output << "<absent>";
  }
  output << '\n';
}

void print_optional(std::ostream& output,
                    const char* name,
                    const RgdOptional<std::string>& value) {
  output << "  " << name << '=';
  if (value.valid) {
    output << escaped(value.value);
  } else {
    output << "<absent>";
  }
  output << '\n';
}

void print_maneuver(std::ostream& output, const RgdManeuver& maneuver) {
  output << "  index=" << maneuver.index << '\n';
  print_optional(output, "maneuverDescription", maneuver.maneuver_description);
  print_optional(output, "maneuverType", maneuver.maneuver_type);
  print_optional(output, "afterManeuverRoadName", maneuver.after_maneuver_road_name);
  print_optional(output, "distanceBetweenManeuver", maneuver.distance_between_maneuver);
  print_optional(output, "distanceBetweenManeuverString",
                 maneuver.distance_between_maneuver_string);
  print_optional(output, "distanceBetweenManeuverUnits",
                 maneuver.distance_between_maneuver_units);
  print_optional(output, "drivingSide", maneuver.driving_side);
  print_optional(output, "junctionType", maneuver.junction_type);
  output << "  junctionElementAngle=[";
  for (std::size_t i = 0; i < maneuver.junction_element_angle.size(); ++i) {
    if (i != 0) {
      output << ',';
    }
    output << maneuver.junction_element_angle[i];
  }
  output << "]\n";
  print_optional(output, "junctionElementExitAngle", maneuver.junction_element_exit_angle);
}

}  // namespace

RgdClient::RgdClient(std::uint16_t component_id,
                     const RgdCapabilities& capabilities,
                     RgdEventSink& sink)
    : component_id_(component_id), capabilities_(capabilities), sink_(sink) {}

bool RgdClient::handle_start_parameters(const std::uint8_t* data, std::size_t size) {
  return handle_component_parameters(RgdMessageType::kStart, data, size);
}

bool RgdClient::handle_stop_parameters(const std::uint8_t* data, std::size_t size) {
  return handle_component_parameters(RgdMessageType::kStop, data, size);
}

bool RgdClient::handle_component_parameters(RgdMessageType type,
                                            const std::uint8_t* data,
                                            std::size_t size) {
  if (data == nullptr) {
    return reject(type, "null TLV buffer");
  }

  std::vector<std::uint16_t> component_ids;
  std::size_t offset = 0;
  while (offset < size) {
    const std::size_t remaining = size - offset;
    if (remaining < 4U) {
      return reject(type, "truncated TLV header");
    }
    const std::uint16_t total_size =
        static_cast<std::uint16_t>((static_cast<std::uint16_t>(data[offset]) << 8U) |
                                   static_cast<std::uint16_t>(data[offset + 1U]));
    const std::uint16_t parameter_id =
        static_cast<std::uint16_t>((static_cast<std::uint16_t>(data[offset + 2U]) << 8U) |
                                   static_cast<std::uint16_t>(data[offset + 3U]));
    if (total_size < 4U) {
      return reject(type, "TLV total length is below 4");
    }
    if (static_cast<std::size_t>(total_size) > remaining) {
      return reject(type, "truncated TLV payload");
    }
    const std::size_t payload_size = static_cast<std::size_t>(total_size) - 4U;

    if (parameter_id == 0U) {
      if (payload_size != 2U) {
        return reject(type, "component parameter length is not 2");
      }
      const std::uint16_t component_id =
          static_cast<std::uint16_t>((static_cast<std::uint16_t>(data[offset + 4U]) << 8U) |
                                     static_cast<std::uint16_t>(data[offset + 5U]));
      if (component_id == 0U) {
        return reject(type, "component ID zero");
      }
      component_ids.push_back(component_id);
    }
    offset += static_cast<std::size_t>(total_size);
  }

  if (!components_match(type, component_ids)) {
    return false;
  }
  const auto event = std::make_shared<RgdComponentEvent>();
  event->component_ids = component_ids;
  if (type == RgdMessageType::kStart) {
    sink_.on_start(event);
  } else {
    sink_.on_stop(event);
  }
  return true;
}

bool RgdClient::components_match(
    RgdMessageType type, const std::vector<std::uint16_t>& component_ids) {
  if (component_id_ == 0U) {
    return reject(type, "configured component ID zero");
  }
  if (component_ids.empty()) {
    return reject(type, "missing component ID");
  }
  for (std::uint16_t id : component_ids) {
    if (id == 0U) {
      return reject(type, "component ID zero");
    }
  }
  if (std::find(component_ids.begin(), component_ids.end(), component_id_) ==
      component_ids.end()) {
    return reject(type, "configured component ID is not present");
  }
  return true;
}

bool RgdClient::handle_update(const RgdUpdate& update) {
  const RgdMessageType type = RgdMessageType::kUpdate;
  if (!components_match(type, update.component_ids)) {
    return false;
  }
  if (exceeds_capacity(update.current_road_name,
                       capabilities_.max_current_road_name_length)) {
    return reject(type, capacity_reason(
                            "currentRoadName", update.current_road_name.value.size(),
                            capabilities_.max_current_road_name_length.value));
  }
  if (exceeds_capacity(update.destination_name,
                       capabilities_.max_destination_name_length)) {
    return reject(type, capacity_reason(
                            "destinationName", update.destination_name.value.size(),
                            capabilities_.max_destination_name_length.value));
  }
  if (capabilities_.max_guidance_maneuver_capacity.valid &&
      update.route_guidance_maneuver_current_list.size() >
          static_cast<std::size_t>(
              capabilities_.max_guidance_maneuver_capacity.value)) {
    return reject(type, capacity_reason(
                            "routeGuidanceManeuverCurrentList",
                            update.route_guidance_maneuver_current_list.size(),
                            capabilities_.max_guidance_maneuver_capacity.value));
  }
  for (const RgdManeuver& maneuver : update.route_guidance_maneuver_current_list) {
    if (exceeds_capacity(maneuver.after_maneuver_road_name,
                         capabilities_.max_after_maneuver_road_name_length)) {
      return reject(type, capacity_reason(
                              "afterManeuverRoadName",
                              maneuver.after_maneuver_road_name.value.size(),
                              capabilities_.max_after_maneuver_road_name_length.value));
    }
    if (exceeds_capacity(maneuver.maneuver_description,
                         capabilities_.max_maneuver_description_length)) {
      return reject(type, capacity_reason(
                              "maneuverDescription",
                              maneuver.maneuver_description.value.size(),
                              capabilities_.max_maneuver_description_length.value));
    }
  }

  sink_.on_update(std::make_shared<RgdUpdate>(update));
  return true;
}

bool RgdClient::handle_maneuver_update(const RgdManeuverUpdate& update) {
  const RgdMessageType type = RgdMessageType::kManeuverUpdate;
  if (!components_match(type, update.component_ids)) {
    return false;
  }
  if (exceeds_capacity(update.after_maneuver_road_name,
                       capabilities_.max_after_maneuver_road_name_length)) {
    return reject(type, capacity_reason(
                            "afterManeuverRoadName",
                            update.after_maneuver_road_name.value.size(),
                            capabilities_.max_after_maneuver_road_name_length.value));
  }
  if (exceeds_capacity(update.maneuver_description,
                       capabilities_.max_maneuver_description_length)) {
    return reject(type, capacity_reason(
                            "maneuverDescription", update.maneuver_description.value.size(),
                            capabilities_.max_maneuver_description_length.value));
  }

  sink_.on_maneuver_update(std::make_shared<RgdManeuverUpdate>(update));
  return true;
}

bool RgdClient::reject(RgdMessageType type, const std::string& reason) {
  RgdRejection rejection;
  rejection.message_type = type;
  rejection.reason = reason;
  sink_.on_rejected(rejection);
  return false;
}

RgdStreamLogger::RgdStreamLogger(std::ostream& output) : output_(output) {}

void RgdStreamLogger::on_start(RgdComponentEventPtr event) {
  output_ << "RGD Start ";
  print_components(output_, event->component_ids);
  output_ << '\n';
}

void RgdStreamLogger::on_stop(RgdComponentEventPtr event) {
  output_ << "RGD Stop ";
  print_components(output_, event->component_ids);
  output_ << '\n';
}

void RgdStreamLogger::on_update(RgdUpdatePtr event) {
  output_ << "RGD Update\n  ";
  print_components(output_, event->component_ids);
  output_ << '\n';
  print_optional(output_, "routeGuidanceState", event->route_guidance_state);
  print_optional(output_, "maneuverState", event->maneuver_state);
  print_optional(output_, "currentRoadName", event->current_road_name);
  print_optional(output_, "destinationName", event->destination_name);
  print_optional(output_, "estimatedTimeOfArrival", event->estimated_time_of_arrival);
  print_optional(output_, "timeRemainingToDestination", event->time_remaining_to_destination);
  print_optional(output_, "distanceRemaining", event->distance_remaining);
  print_optional(output_, "distanceRemainingString", event->distance_remaining_string);
  print_optional(output_, "distanceRemainingUnits", event->distance_remaining_units);
  print_optional(output_, "distanceRemainingToNextManeuver",
                 event->distance_remaining_to_next_maneuver);
  print_optional(output_, "distanceRemainingToNextManeuverString",
                 event->distance_remaining_to_next_maneuver_string);
  print_optional(output_, "distanceRemainingToNextManeuverUnits",
                 event->distance_remaining_to_next_maneuver_units);
  output_ << "  routeGuidanceManeuverCurrentList.count="
          << event->route_guidance_maneuver_current_list.size() << '\n';
  for (std::size_t i = 0; i < event->route_guidance_maneuver_current_list.size(); ++i) {
    output_ << "  routeGuidanceManeuverCurrentList[" << i << "]:\n";
    print_maneuver(output_, event->route_guidance_maneuver_current_list[i]);
  }
  print_optional(output_, "maneuverCount", event->maneuver_count);
  print_optional(output_, "visibleInApp", event->visible_in_app);
}

void RgdStreamLogger::on_maneuver_update(RgdManeuverUpdatePtr event) {
  output_ << "RGD ManeuverUpdate\n  ";
  print_components(output_, event->component_ids);
  output_ << '\n';
  print_maneuver(output_, *event);
}

void RgdStreamLogger::on_rejected(const RgdRejection& rejection) {
  output_ << "RGD Reject message=" << message_name(rejection.message_type)
          << " reason=" << escaped(rejection.reason) << '\n';
}

}  // namespace entryevo
