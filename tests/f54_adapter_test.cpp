#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

#include "acquisition_session.h"
#include "f54_hud.h"

namespace {

using entryevo::AcquisitionSession;
using entryevo::F54DisplayFrame;
using entryevo::F54FrameKind;
using entryevo::F54FrameSink;
using entryevo::F54GuidanceOutput;
using entryevo::F54HandleMap;
using entryevo::F54HudProfile;
using entryevo::F54LayoutDecision;
using entryevo::GuidanceUpdate;
using entryevo::GuidanceView;
using entryevo::RouteState;
using entryevo::SessionToken;

int failures = 0;

void check(bool condition, const char* name) {
  if (!condition) {
    ++failures;
    std::cerr << "FAIL: " << name << '\n';
  }
}

F54HandleMap miniHandles(bool dual = false) {
  F54HandleMap handles;
  handles.frame = 1;
  handles.street = 2;
  handles.distance = 3;
  handles.unit = 4;
  handles.picture_a = 5;
  handles.picture_b = dual ? 6 : 0;
  handles.bar = 0x16;
  return handles;
}

F54LayoutDecision miniLayout(bool dual = false) {
  return entryevo::identify_f54_layout(miniHandles(dual));
}

void handleValidationAllowsSingleAndRejectsDuplicates() {
  check(miniHandles(false).complete() && miniHandles(true).complete(),
        "single and dual object families are complete");
  F54HandleMap handles = miniHandles(true);
  handles.picture_b = handles.picture_a;
  check(!handles.complete(), "duplicate picture handles rejected");
  handles = miniHandles(false);
  handles.unit = 0;
  check(!handles.complete(), "missing mandatory handle rejected");
  handles = miniHandles(false);
  handles.picture_b = handles.street;
  check(!handles.complete(), "optional second picture cannot duplicate a base role");
  handles = miniHandles(true);
  handles.bar = handles.picture_b;
  check(!handles.complete(), "optional bar cannot duplicate a picture");
}

void oemObjectFamiliesSelectDrawingBounds() {
  const F54LayoutDecision single = miniLayout(false);
  check(single.profile == F54HudProfile::kMiniF54 && single.output_enabled &&
            single.picture_box.x0 == 30 && single.picture_box.y0 == 0 &&
            single.picture_box.x1 == 145 && single.picture_box.y1 == 57,
        "single icon uses OEM 116 by 58 domain at thirty zero");
  const F54LayoutDecision dual = miniLayout(true);
  check(dual.profile == F54HudProfile::kMiniF54 && dual.output_enabled &&
            dual.picture_box.x0 == 30 && dual.picture_box.y0 == 10 &&
            dual.picture_box.x1 == 145 && dual.picture_box.y1 == 67,
        "dual icon uses OEM 116 by 58 domain at thirty ten");
  check(!entryevo::identify_f54_layout(F54HandleMap{}).output_enabled,
        "missing HUD handles blocks output");
  F54HandleMap duplicate = miniHandles();
  duplicate.distance = duplicate.street;
  check(!entryevo::identify_f54_layout(duplicate).output_enabled,
        "duplicate HUD handles block output");
}

SessionToken ready(AcquisitionSession* session) {
  const SessionToken token = session->begin_identify();
  session->mark_declaration_patched(token);
  session->mark_identify_accepted(token);
  session->mark_authentication_succeeded(token);
  return token;
}

GuidanceView visibleView() {
  GuidanceUpdate update;
  update.at_ms = 100;
  update.state = RouteState::kActive;
  update.has_maneuver = true;
  update.maneuver_index = 7;
  update.maneuver_type = 2;
  update.distance_m = 450;
  update.distance_text = "450 m";
  update.road = "Test Road";
  GuidanceView view;
  view.visible = true;
  view.maneuver = update;
  return view;
}

class RecordingSink : public F54FrameSink {
 public:
  bool emit(const F54DisplayFrame& frame) override {
    if (fail_next) {
      fail_next = false;
      return false;
    }
    frames.push_back(frame);
    return true;
  }

  std::vector<F54DisplayFrame> frames;
  bool fail_next = false;
};

void outputEmitsTransportNeutralGuidanceAndClear() {
  RecordingSink sink;
  F54GuidanceOutput output(sink);
  AcquisitionSession session;
  const SessionToken token = ready(&session);
  output.set_layout(miniLayout());
  check(output.update(token, session, visibleView()), "valid guidance accepted");
  check(sink.frames.size() == 1 && output.owns_output(), "one frame drawn");
  const auto& frame = sink.frames.back();
  check(frame.kind == F54FrameKind::kGuidance && frame.generation == token.generation &&
            frame.terminal == 0x82 && frame.instance == 0 &&
            frame.guidance.road == "Test Road" && frame.handles.complete(),
        "frame carries session terminal layout and guidance snapshot");

  session.end(token);
  check(output.clear(token), "owner generation can clear after session end");
  check(sink.frames.size() == 2 &&
            sink.frames.back().kind == F54FrameKind::kClear &&
            !output.owns_output(),
        "explicit cleanup emits one clear");
  check(output.clear(token) && sink.frames.size() == 2,
        "repeated clear is idempotent");
}

void staleGenerationCannotDrawOrClearNewOutput() {
  RecordingSink sink;
  F54GuidanceOutput output(sink);
  AcquisitionSession session;
  const SessionToken old = ready(&session);
  output.set_layout(miniLayout());
  check(output.update(old, session, visibleView()), "old generation initially draws");

  const SessionToken current = ready(&session);
  check(!output.update(old, session, visibleView()), "stale generation cannot draw");
  check(output.clear(old) && !output.owns_output(),
        "previous owner can clean up its own frame during reconnect");
  check(output.update(current, session, visibleView()), "new generation takes ownership");
  check(!output.clear(old) && output.owns_output(),
        "old generation cannot clear new generation output");
  check(output.clear(current), "current owner clears normally");
}

void disabledLayoutAndOemNavigationSuppressOutput() {
  RecordingSink sink;
  F54GuidanceOutput output(sink);
  AcquisitionSession session;
  const SessionToken token = ready(&session);
  check(!output.update(token, session, visibleView()) && sink.frames.empty(),
        "default unknown layout blocks output");

  output.set_layout(miniLayout());
  output.set_oem_navigation_active(true);
  check(!output.update(token, session, visibleView()) && sink.frames.empty(),
        "OEM navigation has priority before drawing");
  output.set_oem_navigation_active(false);
  check(output.update(token, session, visibleView()), "CarPlay can draw after OEM yields");
  output.set_oem_navigation_active(true);
  check(sink.frames.back().kind == F54FrameKind::kClear && !output.owns_output(),
        "OEM takeover clears owned CarPlay frame");
}

void sinkFailureDoesNotCreatePhantomOwnership() {
  RecordingSink sink;
  F54GuidanceOutput output(sink);
  AcquisitionSession session;
  const SessionToken token = ready(&session);
  output.set_layout(miniLayout());
  sink.fail_next = true;
  check(!output.update(token, session, visibleView()) && !output.owns_output(),
        "failed emit leaves output unowned");
  check(output.update(token, session, visibleView()), "later successful emit recovers");
  sink.fail_next = true;
  check(!output.clear(token) && output.owns_output(),
        "failed clear retains ownership for retry");
  check(output.clear(token) && !output.owns_output(), "clear retry succeeds");
}

void unchangedLayoutDoesNotClearOwnedOutput() {
  RecordingSink sink;
  F54GuidanceOutput output(sink);
  AcquisitionSession session;
  const SessionToken token = ready(&session);
  output.set_layout(miniLayout());
  check(output.update(token, session, visibleView()) && sink.frames.size() == 1,
        "initial output drawn");
  output.set_layout(miniLayout());
  output.set_layout(miniLayout());
  check(output.owns_output() && sink.frames.size() == 1,
        "repeated identical layout does not emit a clear");
}

}  // namespace

int main() {
  handleValidationAllowsSingleAndRejectsDuplicates();
  oemObjectFamiliesSelectDrawingBounds();
  outputEmitsTransportNeutralGuidanceAndClear();
  staleGenerationCannotDrawOrClearNewOutput();
  disabledLayoutAndOemNavigationSuppressOutput();
  sinkFailureDoesNotCreatePhantomOwnership();
  unchangedLayoutDoesNotClearOwnedOutput();
  if (failures != 0) {
    std::cerr << failures << " F54 adapter test(s) failed\n";
    return EXIT_FAILURE;
  }
  std::cout << "All F54 OEM layout and output adapter tests passed\n";
  return EXIT_SUCCESS;
}
