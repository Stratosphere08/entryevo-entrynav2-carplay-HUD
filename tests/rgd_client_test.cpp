#include <cstdlib>
#include <iostream>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

#include "rgd_client.h"

namespace {

using entryevo::RgdCapabilities;
using entryevo::RgdClient;
using entryevo::RgdComponentEventPtr;
using entryevo::RgdEventSink;
using entryevo::RgdManeuver;
using entryevo::RgdManeuverUpdate;
using entryevo::RgdManeuverUpdatePtr;
using entryevo::RgdMessageType;
using entryevo::RgdOptional;
using entryevo::RgdRejection;
using entryevo::RgdStreamLogger;
using entryevo::RgdUpdate;
using entryevo::RgdUpdatePtr;

const std::uint16_t kComponentId = 0x0f0e;
int failures = 0;

void check(bool condition, const char* name) {
  if (!condition) {
    ++failures;
    std::cerr << "FAIL: " << name << '\n';
  }
}

template <typename T>
RgdOptional<T> present(const T& value) {
  RgdOptional<T> result;
  result.valid = true;
  result.value = value;
  return result;
}

template <typename T, typename A, typename B>
RgdOptional<T> present(const A& first, const B& second) {
  RgdOptional<T> result;
  result.valid = true;
  result.value = T(first, second);
  return result;
}

RgdCapabilities testCapabilities() {
  RgdCapabilities capabilities;
  capabilities.max_current_road_name_length = present<std::uint16_t>(16);
  capabilities.max_destination_name_length = present<std::uint16_t>(16);
  capabilities.max_after_maneuver_road_name_length = present<std::uint16_t>(16);
  capabilities.max_maneuver_description_length = present<std::uint16_t>(32);
  capabilities.max_guidance_maneuver_capacity = present<std::uint16_t>(2);
  return capabilities;
}

class RecordingSink : public RgdEventSink {
 public:
  void on_start(RgdComponentEventPtr event) override { starts.push_back(event); }
  void on_stop(RgdComponentEventPtr event) override { stops.push_back(event); }
  void on_update(RgdUpdatePtr event) override { updates.push_back(event); }
  void on_maneuver_update(RgdManeuverUpdatePtr event) override {
    maneuver_updates.push_back(event);
  }
  void on_rejected(const RgdRejection& rejection) override {
    rejections.push_back(rejection);
  }

  std::vector<RgdComponentEventPtr> starts;
  std::vector<RgdComponentEventPtr> stops;
  std::vector<RgdUpdatePtr> updates;
  std::vector<RgdManeuverUpdatePtr> maneuver_updates;
  std::vector<RgdRejection> rejections;
};

struct Fixture {
  Fixture() : capabilities(testCapabilities()), client(kComponentId, capabilities, sink) {}

  RgdCapabilities capabilities;
  RecordingSink sink;
  RgdClient client;
};

RgdUpdate minimalUpdate() {
  RgdUpdate update;
  update.component_ids.push_back(kComponentId);
  return update;
}

RgdManeuverUpdate minimalManeuverUpdate() {
  RgdManeuverUpdate update;
  update.component_ids.push_back(kComponentId);
  update.index = 9;
  return update;
}

void startStopDecodeAndSkipUnknownParameters() {
  Fixture fixture;
  const std::uint8_t start[] = {
      0x00, 0x07, 0x00, 0x99, 0xaa, 0xbb, 0xcc,
      0x00, 0x06, 0x00, 0x00, 0x0f, 0x0e,
      0x00, 0x04, 0x12, 0x34,
      0x00, 0x06, 0x00, 0x00, 0x0f, 0x0e,
  };
  const std::uint8_t stop[] = {
      0x00, 0x06, 0x00, 0x00, 0x0f, 0x0e,
      0x00, 0x05, 0x00, 0x01, 0xff,
  };
  check(fixture.client.handle_start_parameters(start, sizeof(start)),
        "Start TLV with unknown parameters accepted");
  check(fixture.client.handle_stop_parameters(stop, sizeof(stop)),
        "Stop TLV with unknown parameter accepted");
  check(fixture.sink.starts.size() == 1 && fixture.sink.stops.size() == 1,
        "Start and Stop each emitted once");
  check(fixture.sink.starts.at(0)->component_ids.size() == 2,
        "repeated parameter zero produces a component list");
  check(fixture.sink.starts.at(0)->component_ids.at(0) == kComponentId &&
            fixture.sink.starts.at(0)->component_ids.at(1) == kComponentId,
        "big-endian component IDs retained");
  check(fixture.sink.rejections.empty(), "valid Start and Stop are not rejected");
}

void malformedStartStopTlvIsRejected() {
  Fixture fixture;
  const std::vector<std::vector<std::uint8_t>> malformed = {
      {},
      {0x00},
      {0x00, 0x00, 0x00},
      {0x00, 0x03, 0x00, 0x01, 0x01},
      {0x00, 0x07, 0x00, 0x00, 0x00, 0x01},
      {0x00, 0x06, 0x00, 0x00, 0x0f},
      {0x00, 0x06, 0x00, 0x00, 0x00, 0x00},
      {0x00, 0x06, 0x00, 0x00, 0x12, 0x34},
      {0x00, 0x04, 0x00, 0x99},
  };
  for (const auto& bytes : malformed) {
    const std::uint8_t* data = bytes.empty() ? reinterpret_cast<const std::uint8_t*>("") : bytes.data();
    check(!fixture.client.handle_start_parameters(data, bytes.size()),
          "malformed or unmatched Start TLV rejected");
  }
  check(!fixture.client.handle_stop_parameters(nullptr, 0), "null empty Stop buffer rejected");
  check(!fixture.client.handle_stop_parameters(nullptr, 6), "null nonempty Stop buffer rejected");
  check(fixture.sink.starts.empty() && fixture.sink.stops.empty(),
        "bad Start and Stop inputs emit no normal events");
  check(fixture.sink.rejections.size() == malformed.size() + 2,
        "every bad Start and Stop input emits one rejection");
}

RgdUpdate fullUpdate() {
  RgdUpdate update = minimalUpdate();
  update.component_ids.push_back(0x1234);
  update.route_guidance_state = present<std::uint8_t>(255);
  update.maneuver_state = present<std::uint8_t>(254);
  update.current_road_name = present<std::string>("Current Road");
  update.destination_name = present<std::string>("Destination");
  update.estimated_time_of_arrival =
      present<std::uint64_t>(std::numeric_limits<std::uint64_t>::max());
  update.time_remaining_to_destination = present<std::uint64_t>(123456789);
  update.distance_remaining = present<std::uint32_t>(450);
  update.distance_remaining_string = present<std::string>("raw distance text");
  update.distance_remaining_units = present<std::uint8_t>(250);
  update.distance_remaining_to_next_maneuver =
      present<std::uint32_t>(std::numeric_limits<std::uint32_t>::max());
  update.distance_remaining_to_next_maneuver_string = present<std::string>("next raw text");
  update.distance_remaining_to_next_maneuver_units = present<std::uint8_t>(251);
  update.maneuver_count = present<std::uint16_t>(65535);
  update.visible_in_app = present<bool>(true);

  RgdManeuver maneuver;
  maneuver.index = 65535;
  maneuver.maneuver_description = present<std::string>("Turn description");
  maneuver.maneuver_type = present<std::uint8_t>(255);
  maneuver.after_maneuver_road_name = present<std::string>("After Road");
  maneuver.distance_between_maneuver = present<std::uint32_t>(4000000000U);
  maneuver.distance_between_maneuver_string = present<std::string>("between raw text");
  maneuver.distance_between_maneuver_units = present<std::uint8_t>(252);
  maneuver.driving_side = present<std::uint8_t>(253);
  maneuver.junction_type = present<std::uint8_t>(254);
  maneuver.junction_element_angle.push_back(0);
  maneuver.junction_element_angle.push_back(65535);
  maneuver.junction_element_exit_angle = present<std::uint16_t>(65535);
  update.route_guidance_maneuver_current_list.push_back(maneuver);
  return update;
}

void updateIsCopiedAndRawValuesAreRetained() {
  Fixture fixture;
  RgdUpdate update = fullUpdate();
  check(fixture.client.handle_update(update), "fully populated Update accepted");
  check(fixture.sink.updates.size() == 1, "Update emitted once");
  const RgdUpdatePtr saved = fixture.sink.updates.at(0);
  check(saved->route_guidance_state.value == 255 && saved->maneuver_state.value == 254,
        "unknown enum octets retained without range checks");
  check(saved->estimated_time_of_arrival.value ==
            std::numeric_limits<std::uint64_t>::max(),
        "raw 64-bit time retained");
  check(saved->distance_remaining_to_next_maneuver.value ==
            std::numeric_limits<std::uint32_t>::max(),
        "raw 32-bit distance retained");
  check(saved->route_guidance_maneuver_current_list.at(0).index == 65535 &&
            saved->route_guidance_maneuver_current_list.at(0).maneuver_type.value == 255,
        "maneuver index and enum retained without semantic guessing");

  update.component_ids.at(0) = 1;
  update.current_road_name.value = "changed";
  update.route_guidance_maneuver_current_list.at(0).maneuver_description.value = "changed";
  update.route_guidance_maneuver_current_list.at(0).junction_element_angle.at(0) = 99;
  update.route_guidance_maneuver_current_list.clear();
  check(saved->component_ids.at(0) == kComponentId, "component list deep copied");
  check(saved->current_road_name.value == "Current Road", "Update string deep copied");
  check(saved->route_guidance_maneuver_current_list.size() == 1 &&
            saved->route_guidance_maneuver_current_list.at(0).maneuver_description.value ==
                "Turn description" &&
            saved->route_guidance_maneuver_current_list.at(0).junction_element_angle.at(0) == 0,
        "nested maneuver, strings and angle array deep copied");
}

void maneuverUpdateIsCopiedAndRawValuesAreRetained() {
  Fixture fixture;
  RgdManeuverUpdate update = minimalManeuverUpdate();
  update.maneuver_description = present<std::string>("Keep left");
  update.maneuver_type = present<std::uint8_t>(200);
  update.after_maneuver_road_name = present<std::string>("Next Road");
  update.distance_between_maneuver = present<std::uint32_t>(1234);
  update.distance_between_maneuver_string = present<std::string>("raw text");
  update.distance_between_maneuver_units = present<std::uint8_t>(201);
  update.driving_side = present<std::uint8_t>(202);
  update.junction_type = present<std::uint8_t>(203);
  update.junction_element_angle = {1, 32768, 65535};
  update.junction_element_exit_angle = present<std::uint16_t>(32768);

  check(fixture.client.handle_maneuver_update(update), "ManeuverUpdate accepted");
  check(fixture.sink.maneuver_updates.size() == 1, "ManeuverUpdate emitted once");
  const RgdManeuverUpdatePtr saved = fixture.sink.maneuver_updates.at(0);
  update.component_ids.at(0) = 1;
  update.after_maneuver_road_name.value = "changed";
  update.junction_element_angle.at(0) = 99;
  check(saved->component_ids.at(0) == kComponentId &&
            saved->after_maneuver_road_name.value == "Next Road" &&
            saved->junction_element_angle.at(0) == 1,
        "ManeuverUpdate owns independent strings and arrays");
  check(saved->maneuver_type.value == 200 && saved->junction_element_exit_angle.value == 32768,
        "ManeuverUpdate raw enum and angle retained");
}

void missingOptionalFieldsAreAccepted() {
  Fixture fixture;
  check(fixture.client.handle_update(minimalUpdate()), "minimal Update accepted");
  check(fixture.client.handle_maneuver_update(minimalManeuverUpdate()),
        "minimal ManeuverUpdate accepted");
  check(fixture.sink.updates.size() == 1 &&
            !fixture.sink.updates.at(0)->current_road_name.valid &&
            !fixture.sink.updates.at(0)->estimated_time_of_arrival.valid &&
            fixture.sink.updates.at(0)->route_guidance_maneuver_current_list.empty(),
        "missing Update optionals remain absent");
  check(fixture.sink.maneuver_updates.size() == 1 &&
            !fixture.sink.maneuver_updates.at(0)->maneuver_description.valid &&
            fixture.sink.maneuver_updates.at(0)->junction_element_angle.empty(),
        "missing ManeuverUpdate optionals remain absent");
}

void unknownZeroAndMissingComponentsAreRejected() {
  Fixture fixture;
  RgdUpdate update = minimalUpdate();
  update.component_ids.at(0) = 0x1234;
  check(!fixture.client.handle_update(update), "unknown Update component rejected");
  update.component_ids.at(0) = 0;
  check(!fixture.client.handle_update(update), "zero Update component rejected");
  update.component_ids.clear();
  check(!fixture.client.handle_update(update), "missing Update component rejected");

  RgdManeuverUpdate maneuver = minimalManeuverUpdate();
  maneuver.component_ids.at(0) = 0x1234;
  check(!fixture.client.handle_maneuver_update(maneuver),
        "unknown ManeuverUpdate component rejected");
  check(fixture.sink.updates.empty() && fixture.sink.maneuver_updates.empty(),
        "component mismatch never reaches normal callbacks");
  check(fixture.sink.rejections.size() == 4, "four component rejections reported");
}

void updateCapacitiesAreEnforced() {
  {
    Fixture fixture;
    RgdUpdate update = minimalUpdate();
    update.current_road_name = present<std::string>(17, 'c');
    check(!fixture.client.handle_update(update) && fixture.sink.updates.empty(),
          "current road name capacity enforced");
  }
  {
    Fixture fixture;
    RgdUpdate update = minimalUpdate();
    update.destination_name = present<std::string>(17, 'd');
    check(!fixture.client.handle_update(update) && fixture.sink.updates.empty(),
          "destination name capacity enforced");
  }
  {
    Fixture fixture;
    RgdUpdate update = minimalUpdate();
    update.route_guidance_maneuver_current_list.resize(3);
    check(!fixture.client.handle_update(update) && fixture.sink.updates.empty(),
          "current maneuver list capacity enforced");
  }
  {
    Fixture fixture;
    RgdUpdate update = minimalUpdate();
    RgdManeuver maneuver;
    maneuver.after_maneuver_road_name = present<std::string>(17, 'a');
    update.route_guidance_maneuver_current_list.push_back(maneuver);
    check(!fixture.client.handle_update(update) && fixture.sink.updates.empty(),
          "nested after-maneuver road name capacity enforced");
  }
  {
    Fixture fixture;
    RgdUpdate update = minimalUpdate();
    RgdManeuver maneuver;
    maneuver.maneuver_description = present<std::string>(33, 'm');
    update.route_guidance_maneuver_current_list.push_back(maneuver);
    check(!fixture.client.handle_update(update) && fixture.sink.updates.empty(),
          "nested maneuver description capacity enforced");
  }
}

void maneuverCapacitiesAreEnforced() {
  {
    Fixture fixture;
    RgdManeuverUpdate update = minimalManeuverUpdate();
    update.after_maneuver_road_name = present<std::string>(17, 'a');
    check(!fixture.client.handle_maneuver_update(update) &&
              fixture.sink.maneuver_updates.empty(),
          "ManeuverUpdate after-maneuver road capacity enforced");
  }
  {
    Fixture fixture;
    RgdManeuverUpdate update = minimalManeuverUpdate();
    update.maneuver_description = present<std::string>(33, 'm');
    check(!fixture.client.handle_maneuver_update(update) &&
              fixture.sink.maneuver_updates.empty(),
          "ManeuverUpdate description capacity enforced");
  }
}

void exactCapacityBoundariesAreAccepted() {
  Fixture fixture;
  RgdUpdate update = minimalUpdate();
  update.current_road_name = present<std::string>(16, 'c');
  update.destination_name = present<std::string>(16, 'd');
  RgdManeuver maneuver;
  maneuver.after_maneuver_road_name = present<std::string>(16, 'a');
  maneuver.maneuver_description = present<std::string>(32, 'm');
  update.route_guidance_maneuver_current_list.assign(2, maneuver);
  check(fixture.client.handle_update(update), "values exactly at declared capacities accepted");
  check(fixture.sink.updates.size() == 1 && fixture.sink.rejections.empty(),
        "capacity boundary is inclusive");
}

void undeclaredCapacitiesDoNotInventLimits() {
  RecordingSink sink;
  RgdCapabilities capabilities;
  RgdClient client(kComponentId, capabilities, sink);
  RgdUpdate update = minimalUpdate();
  update.current_road_name = present<std::string>(1000, 'c');
  update.route_guidance_maneuver_current_list.resize(100);
  check(client.handle_update(update), "absent declarations impose no synthetic capacity");
  check(sink.updates.size() == 1, "unrestricted Update emitted");
}

void zeroConfiguredComponentIsRejected() {
  RecordingSink sink;
  RgdClient client(0, testCapabilities(), sink);
  check(!client.handle_update(minimalUpdate()), "zero configured component is invalid");
  check(sink.updates.empty() && sink.rejections.size() == 1,
        "invalid configuration only emits rejection");
}

void streamLoggerPrintsAllEventKindsAndRawNumbers() {
  std::ostringstream output;
  RgdStreamLogger logger(output);
  RgdClient client(kComponentId, testCapabilities(), logger);
  const std::uint8_t component[] = {0x00, 0x06, 0x00, 0x00, 0x0f, 0x0e};
  check(client.handle_start_parameters(component, sizeof(component)), "logger Start accepted");
  check(client.handle_stop_parameters(component, sizeof(component)), "logger Stop accepted");
  RgdUpdate update = minimalUpdate();
  update.current_road_name = present<std::string>("A\nB");
  update.distance_remaining = present<std::uint32_t>(450);
  check(client.handle_update(update), "logger Update accepted");
  check(client.handle_maneuver_update(minimalManeuverUpdate()),
        "logger ManeuverUpdate accepted");
  RgdUpdate unknown = minimalUpdate();
  unknown.component_ids.at(0) = 1;
  check(!client.handle_update(unknown), "logger rejection accepted as false result");

  const std::string text = output.str();
  check(text.find("RGD Start componentID=[3854]") != std::string::npos,
        "logger prints Start and raw component ID");
  check(text.find("RGD Stop componentID=[3854]") != std::string::npos,
        "logger prints Stop");
  check(text.find("RGD Update\n") != std::string::npos &&
            text.find("RGD ManeuverUpdate\n") != std::string::npos,
        "logger prints Update and ManeuverUpdate");
  check(text.find("distanceRemaining=450\n") != std::string::npos &&
            text.find("distanceRemaining=450 m") == std::string::npos,
        "logger preserves raw distance without unit conversion");
  check(text.find("currentRoadName=\"A\\nB\"") != std::string::npos,
        "logger escapes embedded newline");
  check(text.find("estimatedTimeOfArrival=<absent>") != std::string::npos,
        "logger marks absent optional values");
  check(text.find("RGD Reject message=Update") != std::string::npos,
        "logger prints rejection event");
}

}  // namespace

int main() {
  startStopDecodeAndSkipUnknownParameters();
  malformedStartStopTlvIsRejected();
  updateIsCopiedAndRawValuesAreRetained();
  maneuverUpdateIsCopiedAndRawValuesAreRetained();
  missingOptionalFieldsAreAccepted();
  unknownZeroAndMissingComponentsAreRejected();
  updateCapacitiesAreEnforced();
  maneuverCapacitiesAreEnforced();
  exactCapacityBoundariesAreAccepted();
  undeclaredCapacitiesDoNotInventLimits();
  zeroConfiguredComponentIsRejected();
  streamLoggerPrintsAllEventKindsAndRawNumbers();
  if (failures != 0) {
    std::cerr << failures << " RGD client test(s) failed\n";
    return EXIT_FAILURE;
  }
  std::cout << "All RGD client tests passed\n";
  return EXIT_SUCCESS;
}
