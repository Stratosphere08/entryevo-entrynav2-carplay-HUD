#ifndef ENTRYEVO_F54_MOST_H
#define ENTRYEVO_F54_MOST_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "entryevo_vmost.h"
#include "f54_hud.h"

namespace entryevo {

// MOST protocol constants verified against EntryNav2 vmostd (channel must be 0),
// EntryNav2-Android-Auto (kombi_most.cpp) and MINI F54 car-verified
// nbtevo-carplay-advanced (hud.h / hudhandles.h).
constexpr std::uint8_t kRegistryFblock = 0x02;
constexpr std::uint16_t kRegistryFkt = 0x0a01;
constexpr std::uint16_t kRegistryAddress = 0x0100;

constexpr std::uint8_t kHudFblock = 0x82;
constexpr std::uint8_t kHudInstanceHud = 0x00;
constexpr std::uint8_t kHudInstanceKombi = 0x02;

constexpr std::uint32_t kMostControlChannel = 0;
constexpr std::uint32_t kMostHighChannel = 1;
constexpr std::uint32_t kMostPacketizerChannel = 2;
constexpr std::uint32_t kMostOpProcessingAck = 0x0e;

constexpr std::uint16_t kHudCreateInstance = 0x0200;
constexpr std::uint16_t kHudSetVisibility = 0x0204;
constexpr std::uint16_t kHudSwitchVisibility = 0x020e;
constexpr std::uint16_t kHudSetText = 0x0210;
constexpr std::uint16_t kHudSetLineWidth = 0x0219;
constexpr std::uint16_t kHudSetFillColor = 0x021b;
constexpr std::uint16_t kHudAddPolygon = 0x021d;
constexpr std::uint16_t kHudRemoveAll = 0x0220;
constexpr std::uint16_t kHudFrameAddItem = 0x022b;
constexpr std::uint16_t kHudImageGetSize = 0x0c04;

// F54 car-verified OEM palette indices (nbtevo-carplay-advanced/src/hud.h).
// Index 5 is MINI F54's native OEM approach accent color: green in daytime and
// automatically switches to amber-orange in nighttime with instrument lighting.
constexpr std::uint8_t kHudColorMain = 4;    // primary bright foreground
constexpr std::uint8_t kHudColorDim = 3;     // grey context tone for side roads & inactive lanes
constexpr std::uint8_t kHudColorAccent = 5;  // OEM day-green / night-orange accent

struct F54MostCall {
  std::uint16_t function = 0;
  std::uint32_t operation = kMostOpStartResultAck;
  std::vector<std::uint8_t> data;
};

struct F54Point {
  std::uint16_t x = 0;
  std::uint16_t y = 0;
};

struct F54Lane {
  std::uint8_t status = 0;  // 0 = not good, 1 = good, 2 = preferred
  int highlight = 1000;     // 1000 = none; degrees otherwise (0 = straight, +right, -left)
  std::vector<int> angles;
};

struct F54ImageSize {
  std::uint16_t handle = 0;
  std::uint16_t width = 0;
  std::uint16_t height = 0;
};

// Passive handle learner (ported from nbtevo-carplay-advanced/src/hudhandles.h).
// Observes OEM navigation's CreateInstance (0x200) and FrameAddItem (0x22B)
// ResultAck replies to learn exact terminal handle numbers without creating or
// colliding with OEM instances.
class F54HandleLearner {
 public:
  void reset();
  void on_create_instance(const std::uint8_t* data, std::size_t size);
  bool on_frame_add_item(const std::uint8_t* data, std::size_t size);

  bool complete() const { return handles_.complete(); }
  const F54HandleMap& handles() const { return handles_; }

 private:
  F54HandleMap handles_;
  std::uint8_t pics_ = 0;
  bool have_frame_ = false;
  bool done_ = false;
  bool text_first_ = false;
};

// MINI F54 default handles (car-verified on 82/00: 1..6).
F54HandleMap f54_default_handles();
F54PictureBox f54_default_picture_box();
F54PictureBox f54_fit_picture_box(std::uint16_t width, std::uint16_t height);

// Registry lookup (0x02/00 0x0a01 Get on channel 0).
VmostMessage f54_registry_request();
bool f54_registry_find_fblock(const std::uint8_t* data, std::size_t size,
                              std::uint8_t fblock, std::uint8_t instance,
                              std::uint16_t* host);
bool f54_registry_find_hud(const std::uint8_t* data, std::size_t size,
                           std::uint16_t* host);

// ImageGetSize (0xC04) probe & parser (supports both 6-byte F54 and 7-byte 6WB).
F54MostCall f54_image_get_size_call(std::uint16_t handle, bool with_flag);
bool f54_parse_image_size(const std::uint8_t* data, std::size_t size,
                          F54ImageSize* out);

// HUDTerminal drawing primitives (all op = 6 StartResultAck, channel = 0).
F54MostCall f54_show_call(std::uint16_t handle, bool visible);
F54MostCall f54_swap_call(std::uint16_t hide, std::uint16_t show);
F54MostCall f54_text_call(std::uint16_t handle, const std::string& utf8);
F54MostCall f54_empty_call(std::uint16_t handle);
F54MostCall f54_line_call(std::uint16_t handle, std::uint8_t width);
F54MostCall f54_fill_call(std::uint16_t handle, std::uint8_t colour);
F54MostCall f54_polygon_call(std::uint16_t handle,
                             const std::vector<F54Point>& points);

std::string f54_unit_label(std::uint32_t display_distance_unit);
bool f54_parse_lanes(const std::string& encoded, std::vector<F54Lane>* out);
// Returns 0..10 approach countdown level (0 = outside countdown zone;
// 10 -> 1 drains smoothly as remaining distance approaches 0m, matching OEM).
int f54_approach_level(const GuidanceUpdate& guidance);

std::vector<F54MostCall> f54_draw_picture_calls(const F54DisplayFrame& frame,
                                                std::uint16_t target_buffer,
                                                std::uint16_t canvas_width = 120,
                                                std::uint16_t canvas_height = 72);
std::vector<F54MostCall> f54_draw_frame_calls(const F54DisplayFrame& frame,
                                              std::uint16_t visible_buffer,
                                              std::uint16_t* next_visible_buffer,
                                              std::uint16_t canvas_width = 120,
                                              std::uint16_t canvas_height = 72);
std::vector<F54MostCall> f54_clear_frame_calls(const F54HandleMap& handles,
                                               std::uint16_t visible_buffer);

}  // namespace entryevo

#endif
