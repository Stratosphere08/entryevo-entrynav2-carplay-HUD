#include <cstdio>
#include <cstdlib>
#include <vector>

#include "f54_most.h"

namespace {

int failures = 0;

void check(bool condition, const char* message) {
  if (!condition) {
    std::fprintf(stderr, "FAIL: %s\n", message);
    ++failures;
  }
}

void test_registry_and_sizes() {
  const entryevo::VmostMessage req = entryevo::f54_registry_request();
  check(req.address == 0x0100 && req.fblock == 0x02 && req.instance == 0x00 &&
            req.function == 0x0a01 && req.operation == 1 &&
            req.channel == 0 && req.data.size() == 4,
        "registry request uses channel 0 and 0x02/00 0x0a01 Get");

  // 4-byte packed tuples with both 82/00 (HUD) and 82/02 (6WB KOMBI).
  const std::uint8_t reg[] = {
      0x01, 0x00, 0x02, 0x00,
      0x04, 0x10, 0x82, 0x00,
      0x04, 0x10, 0x82, 0x02,
  };
  std::uint16_t hud = 0;
  std::uint16_t kombi = 0;
  check(entryevo::f54_registry_find_fblock(reg, sizeof(reg), 0x82, 0x00, &hud) &&
            hud == 0x0410,
        "registry lookup finds 82/00 HUD host");
  check(entryevo::f54_registry_find_fblock(reg, sizeof(reg), 0x82, 0x02, &kombi) &&
            kombi == 0x0410,
        "registry lookup finds 82/02 KOMBI host");

  // 0xC04 ImageGetSize (6-byte MINI F54 and 7-byte BMW 6WB answers).
  const entryevo::F54MostCall probe2 = entryevo::f54_image_get_size_call(5, false);
  check(probe2.function == 0x0c04 && probe2.operation == 6 &&
            probe2.data.size() == 2 && probe2.data[1] == 5,
        "2-byte F54 ImageGetSize call uses op 6");

  const std::uint8_t ans_f54[6] = {0x00, 0x05, 0x00, 0x78, 0x00, 0x48};  // 120x72
  entryevo::F54ImageSize sz;
  check(entryevo::f54_parse_image_size(ans_f54, sizeof(ans_f54), &sz) &&
            sz.handle == 5 && sz.width == 120 && sz.height == 72,
        "6-byte F54 ImageGetSize parsed (120x72)");
  const entryevo::F54PictureBox box_f54 =
      entryevo::f54_fit_picture_box(sz.width, sz.height);
  check(box_f54.x0 == 35 && box_f54.y0 == 15 && box_f54.x1 == 85 &&
            box_f54.y1 == 65,
        "120x72 fits car-verified MINI F54 box (35,15)-(85,65)");

  const std::uint8_t ans_6wb[7] = {0x00, 0x1f, 0x01, 0x00, 0xdd, 0x00, 0x9e};  // 221x158
  check(entryevo::f54_parse_image_size(ans_6wb, sizeof(ans_6wb), &sz) &&
            sz.handle == 0x1f && sz.width == 221 && sz.height == 158,
        "7-byte 6WB ImageGetSize parsed (221x158)");
}

void test_handle_learner() {
  entryevo::F54HandleLearner learner;
  auto add = [&](std::uint16_t frame, std::uint16_t item, std::uint16_t kind) {
    const std::uint8_t d[7] = {
        static_cast<std::uint8_t>(frame >> 8), static_cast<std::uint8_t>(frame),
        static_cast<std::uint8_t>(item >> 8), static_cast<std::uint8_t>(item),
        0, static_cast<std::uint8_t>(kind >> 8), static_cast<std::uint8_t>(kind),
    };
    return learner.on_frame_add_item(d, sizeof(d));
  };
  check(!add(0x17, 0x1f, 4), "pic A learned");
  check(!add(0x17, 0x20, 4), "pic B learned");
  check(!add(0x17, 0x1a, 3), "street learned");
  check(!add(0x17, 0x1b, 5), "distance learned");
  check(add(0x17, 0x1c, 2), "unit completes learned handle map");
  check(learner.complete() && learner.handles().frame == 0x17 &&
            learner.handles().picture_a == 0x1f &&
            learner.handles().picture_b == 0x20,
        "passive learner recovers non-default cluster handles");
}

void test_draw_and_lanes_op6() {
  entryevo::F54DisplayFrame frame;
  frame.kind = entryevo::F54FrameKind::kGuidance;
  frame.handles = entryevo::f54_default_handles();
  frame.picture_box = entryevo::f54_default_picture_box();
  frame.guidance.maneuver_type = 6;  // NORMAL_RIGHT
  frame.guidance.distance_text = "200";
  frame.guidance.display_distance_unit = 1;
  frame.guidance.road = "TEST RD";
  frame.guidance.lanes = "0/1000/0;1/90/0,90;2/90/90";

  std::vector<entryevo::F54Lane> parsed;
  check(entryevo::f54_parse_lanes(frame.guidance.lanes, &parsed) &&
            parsed.size() == 3 && parsed[1].angles.size() == 2 &&
            parsed[2].highlight == 90,
        "lane guidance string parses 3 lanes with angles and highlights");

  std::uint16_t next_buf = 0;
  const std::vector<entryevo::F54MostCall> calls =
      entryevo::f54_draw_frame_calls(frame, 0, &next_buf, 120, 72);
  check(!calls.empty() && next_buf == 5, "first draw targets buffer A (5)");

  bool all_op6 = true;
  bool saw_dim_color = false;
  bool saw_main_color = false;
  int polygons = 0;
  for (const entryevo::F54MostCall& c : calls) {
    if (c.operation != entryevo::kMostOpStartResultAck) all_op6 = false;
    if (c.function == entryevo::kHudSetFillColor && c.data.size() == 3) {
      if (c.data[2] == entryevo::kHudColorDim) saw_dim_color = true;
      if (c.data[2] == entryevo::kHudColorMain) saw_main_color = true;
    }
    if (c.function == entryevo::kHudAddPolygon) ++polygons;
  }
  check(all_op6, "all HUDTerminal calls use op 6 (StartResultAck)");
  check(saw_dim_color && saw_main_color && polygons >= 8,
        "lane guidance draws both dim context lanes (color 3) and active arrows (color 4)");

  // Second draw double-buffers to buffer B (6) via SwitchVisibility (0x20E).
  std::uint16_t second_buf = 0;
  const std::vector<entryevo::F54MostCall> second =
      entryevo::f54_draw_frame_calls(frame, next_buf, &second_buf, 120, 72);
  bool saw_swap = false;
  for (const entryevo::F54MostCall& c : second) {
    if (c.function == entryevo::kHudSwitchVisibility && c.operation == 6) {
      saw_swap = true;
    }
  }
  check(second_buf == 6 && saw_swap,
        "second draw swaps from buffer 5 to buffer 6 via op=6 SwitchVisibility");
}

void test_oem_junction_and_capsule_bar() {
  entryevo::F54DisplayFrame frame;
  frame.kind = entryevo::F54FrameKind::kGuidance;
  frame.handles = entryevo::f54_default_handles();
  frame.picture_box = entryevo::f54_default_picture_box();
  frame.guidance.maneuver_type = 8;  // AA_TURN_RIGHT
  frame.guidance.distance_m = 200;
  frame.guidance.step_length_m = 800;
  frame.guidance.distance_text = "200";
  frame.guidance.display_distance_unit = 1;
  frame.guidance.road = "[15出口] 京港澳高速";
  frame.guidance.junction_type = 0;
  frame.guidance.exit_angle = 25;
  frame.guidance.junction_angles = "-92,-88,-3,2,25,89,93";
  frame.guidance.lanes = "0/1000/0;2/90/90";

  check(entryevo::f54_approach_level(frame.guidance) == 7,
        "200m in 300m countdown zone yields approach level 7");
  frame.guidance.distance_m = 350;
  check(entryevo::f54_approach_level(frame.guidance) == 0,
        "350m outside 300m countdown zone hides capsule bar");
  frame.guidance.distance_m = 200;

  std::uint16_t next_buf = 0;
  const std::vector<entryevo::F54MostCall> calls =
      entryevo::f54_draw_frame_calls(frame, 0, &next_buf, 120, 72);
  bool saw_accent = false;
  bool saw_dim = false;
  bool saw_main = false;
  int polygons = 0;
  for (const entryevo::F54MostCall& c : calls) {
    if (c.function == entryevo::kHudSetFillColor && c.data.size() == 3) {
      if (c.data[2] == entryevo::kHudColorAccent) saw_accent = true;
      if (c.data[2] == entryevo::kHudColorDim) saw_dim = true;
      if (c.data[2] == entryevo::kHudColorMain) saw_main = true;
    }
    if (c.function == entryevo::kHudAddPolygon) ++polygons;
  }
  check(saw_accent && saw_dim && saw_main && polygons >= 15,
        "OEM junction renders accent casing (5), asphalt/frame (3), route+capsule+lanes (4)");

  // Minimalist Apple Maps-style toll booth icon (maneuver_type == 50).
  frame.guidance.maneuver_type = 50;
  frame.guidance.lanes.clear();
  frame.guidance.distance_m = 250;
  std::uint16_t toll_buf = 0;
  const std::vector<entryevo::F54MostCall> toll_calls =
      entryevo::f54_draw_frame_calls(frame, next_buf, &toll_buf, 120, 72);
  bool toll_accent = false;
  bool toll_main = false;
  for (const entryevo::F54MostCall& c : toll_calls) {
    if (c.function == entryevo::kHudSetFillColor && c.data.size() == 3) {
      if (c.data[2] == entryevo::kHudColorAccent) toll_accent = true;
      if (c.data[2] == entryevo::kHudColorMain) toll_main = true;
    }
  }
  check(toll_accent && toll_main,
        "toll booth icon renders OEM accent outline and bright white kiosk/gate");
}

}  // namespace

int main() {
  test_registry_and_sizes();
  test_handle_learner();
  test_draw_and_lanes_op6();
  test_oem_junction_and_capsule_bar();
  if (failures != 0) {
    std::fprintf(stderr, "%d F54 MOST encoding tests failed\n", failures);
    return 1;
  }
  std::printf("All F54 MOST encoding tests passed\n");
  return 0;
}
