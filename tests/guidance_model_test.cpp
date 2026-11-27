#include <cstdlib>
#include <iostream>
#include <string>

#include "guidance_model.h"

using entryevo::GuidanceModel;
using entryevo::GuidanceUpdate;
using entryevo::RouteState;

namespace {

int failures = 0;

void check(bool condition, const char* name) {
  if (!condition) {
    ++failures;
    std::cerr << "FAIL: " << name << '\n';
  }
}

GuidanceUpdate turn(std::uint64_t at_ms) {
  GuidanceUpdate update;
  update.at_ms = at_ms;
  update.state = RouteState::kActive;
  update.has_maneuver = true;
  update.maneuver_index = 7;
  update.maneuver_type = 2;
  update.distance_m = 450;
  update.distance_text = "450 m";
  update.road = "Prinsengracht";
  return update;
}

void activeManeuverIsVisible() {
  GuidanceModel model;
  model.update(turn(1000));
  const auto view = model.view(1100);
  check(view.visible && !view.holding, "active maneuver visible");
  check(view.maneuver.distance_m == 450, "distance retained");
  check(view.maneuver.road == "Prinsengracht", "road retained");
}

void loadingHoldsPreviousManeuver() {
  GuidanceModel model;
  model.update(turn(1000));
  auto update = turn(2000);
  update.state = RouteState::kLoading;
  update.has_maneuver = false;
  model.update(update);
  const auto view = model.view(10000);
  check(view.visible && view.holding, "loading holds previous maneuver");
}

void shortGapIsHeld() {
  GuidanceModel model(1500);
  model.update(turn(1000));
  auto gap = turn(1200);
  gap.has_maneuver = false;
  model.update(gap);
  const auto view = model.view(2400);
  check(view.visible && view.holding, "short reroute gap held");
}

void staleGuidanceClears() {
  GuidanceModel model(1500);
  model.update(turn(1000));
  check(!model.view(2501).visible, "stale guidance clears");
}

void explicitEndClearsImmediately() {
  GuidanceModel model;
  model.update(turn(1000));
  auto end = turn(1100);
  end.state = RouteState::kEnded;
  end.has_maneuver = false;
  model.update(end);
  check(!model.view(1100).visible, "explicit end clears immediately");
}

void newManeuverAfterGapRestoresDisplay() {
  GuidanceModel model(1500);
  model.update(turn(1000));
  auto gap = turn(1100);
  gap.has_maneuver = false;
  model.update(gap);
  auto next = turn(2000);
  next.maneuver_index = 8;
  next.distance_m = 80;
  model.update(next);
  const auto view = model.view(2100);
  check(view.visible && !view.holding, "new maneuver ends holding");
  check(view.maneuver.maneuver_index == 8, "new maneuver replaces old");
}

void emptyModelShowsNothing() {
  GuidanceModel model;
  check(!model.view(100).visible, "empty model invisible");
}

}  // namespace

int main() {
  activeManeuverIsVisible();
  loadingHoldsPreviousManeuver();
  shortGapIsHeld();
  staleGuidanceClears();
  explicitEndClearsImmediately();
  newManeuverAfterGapRestoresDisplay();
  emptyModelShowsNothing();
  if (failures != 0) {
    std::cerr << failures << " test(s) failed\n";
    return EXIT_FAILURE;
  }
  std::cout << "All guidance model tests passed\n";
  return EXIT_SUCCESS;
}
