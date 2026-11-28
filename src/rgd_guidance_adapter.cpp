// Upstream parser and Apple->Android maneuver mapping reference:
// Required Notice: Copyright (c) 2026 nivanikov - EntryNav2 CarPlay Cluster
// Metric display semantics also reference the same fixed EntryNav2 snapshot.

#include "rgd_guidance_adapter.h"

#include <cstring>

#include "guidance_datagram.h"

extern "C" {
#include "iap2_rgd.h"
}

namespace entryevo {
namespace {

RgdAdapterOutcome outcome(RgdAdapterStatus status, const char* reason) {
  return RgdAdapterOutcome{status, reason};
}

enum class PayloadKind {
  kUpdate,
  kManeuver,
};

bool known_id(PayloadKind kind, std::uint16_t id) {
  if (kind == PayloadKind::kUpdate) {
    switch (id) {
      case 0x0001: case 0x0002: case 0x0003: case 0x0004:
      case 0x000a: case 0x000c: case 0x000d: case 0x000e:
      case 0x0010: case 0x0012: case 0x0013:
        return true;
      default:
        return false;
    }
  }
  switch (id) {
    case 0x0001: case 0x0002: case 0x0003: case 0x0004: case 0x0005:
    case 0x0007: case 0x0008: case 0x0009: case 0x000a: case 0x000b:
    case 0x000d:
      return true;
    default:
      return false;
  }
}

bool text_id(PayloadKind kind, std::uint16_t id) {
  if (kind == PayloadKind::kUpdate) {
    return id == 0x0003 || id == 0x0004 || id == 0x0013;
  }
  return id == 0x0002 || id == 0x0004 || id == 0x000d;
}

bool contains_case_insensitive(const std::string& haystack, const char* needle) {
  if (needle == nullptr || needle[0] == '\0') return false;
  const std::size_t nlen = std::strlen(needle);
  if (haystack.size() < nlen) return false;
  for (std::size_t i = 0; i + nlen <= haystack.size(); ++i) {
    bool match = true;
    for (std::size_t j = 0; j < nlen; ++j) {
      unsigned char a = static_cast<unsigned char>(haystack[i + j]);
      unsigned char b = static_cast<unsigned char>(needle[j]);
      if (a >= 'A' && a <= 'Z') a = static_cast<unsigned char>(a - 'A' + 'a');
      if (b >= 'A' && b <= 'Z') b = static_cast<unsigned char>(b - 'A' + 'a');
      if (a != b) {
        match = false;
        break;
      }
    }
    if (match) return true;
  }
  return false;
}

bool is_toll_maneuver(const std::string& desc, const std::string& after_road) {
  return desc.find("收费站") != std::string::npos ||
         after_road.find("收费站") != std::string::npos ||
         contains_case_insensitive(desc, "toll booth") ||
         contains_case_insensitive(desc, "toll plaza") ||
         contains_case_insensitive(after_road, "toll booth") ||
         contains_case_insensitive(after_road, "toll plaza");
}

std::string extract_exit_code_from_text(const std::string& text) {
  // Match English "Exit 15A" / "exit 12" or Chinese "出口15" / "15号出口".
  const std::size_t en = text.find("Exit ");
  const std::size_t en_low = (en == std::string::npos) ? text.find("exit ") : en;
  if (en_low != std::string::npos) {
    std::size_t p = en_low + 5;
    std::string code;
    while (p < text.size() && code.size() < 8) {
      const char c = text[p];
      if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') ||
          (c >= 'a' && c <= 'z') || c == '-') {
        code.push_back(c);
        ++p;
      } else {
        break;
      }
    }
    if (!code.empty()) return code;
  }
  const std::string cn_tag = "出口";
  const std::size_t cn = text.find(cn_tag);
  if (cn != std::string::npos) {
    // Check digits/letters right after "出口" (e.g. "出口15A").
    std::size_t p = cn + cn_tag.size();
    while (p < text.size() && text[p] == ' ') ++p;
    std::string after;
    while (p < text.size() && after.size() < 8) {
      const char c = text[p];
      if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') ||
          (c >= 'a' && c <= 'z')) {
        after.push_back(c);
        ++p;
      } else {
        break;
      }
    }
    if (!after.empty()) return after;
    // Check digits/letters before "号出口" or "出口" (e.g. "15号出口").
    std::size_t end = cn;
    const std::string hao = "号";
    if (end >= hao.size() &&
        text.compare(end - hao.size(), hao.size(), hao) == 0) {
      end -= hao.size();
    }
    std::size_t start = end;
    while (start > 0 && end - start < 8) {
      const char c = text[start - 1];
      if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') ||
          (c >= 'a' && c <= 'z')) {
        --start;
      } else {
        break;
      }
    }
    if (start < end) return text.substr(start, end - start);
  }
  return "";
}

std::string format_road_with_exit(const std::string& road,
                                  const std::string& exit_info) {
  if (exit_info.empty()) return road;
  if (!road.empty() && road.find(exit_info) != std::string::npos) {
    return road;
  }
  const bool has_label =
      exit_info.find("出口") != std::string::npos ||
      contains_case_insensitive(exit_info, "exit");
  const std::string prefix =
      has_label ? ("[" + exit_info + "]") : ("[" + exit_info + "出口]");
  if (road.empty()) return prefix;
  return prefix + " " + road;
}

bool valid_text_value(const std::uint8_t* value, std::size_t size) {
  std::size_t length = size;
  if (length > 0 && value[length - 1] == 0) {
    --length;
  }
  // The fixed upstream parser retains at most 127 bytes plus NUL. Reject
  // longer input rather than silently accepting a truncated UTF-8 string.
  if (length > 127) {
    return false;
  }
  for (std::size_t i = 0; i < length; ++i) {
    if (value[i] == 0) {
      return false;
    }
  }
  return valid_utf8_text(std::string(reinterpret_cast<const char*>(value), length));
}

bool valid_integer_length(PayloadKind kind, std::uint16_t id, std::size_t size) {
  if (kind == PayloadKind::kUpdate) {
    switch (id) {
      case 0x0001: case 0x0002: case 0x000c: case 0x0012: return size == 1;
      case 0x000a: return size == 4;
      case 0x000d: return size >= 2 && size % 2 == 0;
      case 0x000e: return size == 2;
      case 0x0010: return size == 1 || size == 2;
      default: return true;
    }
  }
  switch (id) {
    case 0x0001: case 0x000b: return size == 2;
    case 0x0003: case 0x0007: case 0x0008: case 0x0009: return size == 1;
    case 0x0005: return size == 4;
    case 0x000a: return size % 2 == 0;
    default: return true;
  }
}

bool validate_payload(const std::uint8_t* payload, std::size_t size,
                      PayloadKind kind, bool seen[256], std::string* error) {
  if (payload == nullptr) {
    *error = "null payload";
    return false;
  }
  std::size_t offset = 0;
  while (offset < size) {
    if (size - offset < 4) {
      *error = "trailing TLV bytes";
      return false;
    }
    const std::size_t total =
        (static_cast<std::size_t>(payload[offset]) << 8U) | payload[offset + 1];
    const std::uint16_t id =
        static_cast<std::uint16_t>((static_cast<std::uint16_t>(payload[offset + 2]) << 8U) |
                                   payload[offset + 3]);
    if (total < 4 || total > size - offset) {
      *error = "invalid TLV length";
      return false;
    }
    const std::size_t value_size = total - 4;
    const std::uint8_t* value = payload + offset + 4;
    if (known_id(kind, id)) {
      if (seen[id]) {
        *error = "duplicate known TLV";
        return false;
      }
      seen[id] = true;
      if (!valid_integer_length(kind, id, value_size)) {
        *error = "invalid known integer length";
        return false;
      }
      if (text_id(kind, id) && !valid_text_value(value, value_size)) {
        *error = "invalid, embedded-NUL or truncated text";
        return false;
      }
    }
    offset += total;
  }
  return true;
}

void metric_text(std::uint32_t metres, std::string* text,
                 std::uint32_t* display_unit) {
  if (metres >= 1000) {
    *text = std::to_string(metres / 1000) + "." +
            std::to_string((metres % 1000) / 100);
    *display_unit = 3;
    return;
  }
  const std::uint32_t step = metres < 100 ? 10 : 50;
  std::uint32_t rounded = (metres / step) * step;
  if (rounded < 10) {
    rounded = 10;
  }
  *text = std::to_string(rounded);
  *display_unit = 1;
}

}  // namespace

RgdGuidanceAdapter::RgdGuidanceAdapter() {
  reset_route();
}

SessionToken RgdGuidanceAdapter::begin_identify() {
  const SessionToken token = session_.begin_identify();
  reset_route();
  return token;
}

void RgdGuidanceAdapter::end(const SessionToken& token) {
  if (!session_.is_current(token)) {
    return;
  }
  session_.end(token);
  reset_route();
}

void RgdGuidanceAdapter::reset_route() {
  model_.clear();
  for (ManeuverEntry& entry : maneuvers_) {
    entry = ManeuverEntry{};
  }
  for (LaneEntry& entry : lanes_) {
    entry = LaneEntry{};
  }
  have_update_ = false;
  has_route_state_ = false;
  current_route_state_ = 0;
  current_index_ = 0;
  current_distance_m_ = 0;
  current_road_.clear();
  has_lane_index_ = false;
  lane_showing_ = false;
  current_lane_index_ = 0;
}

const RgdGuidanceAdapter::ManeuverEntry*
RgdGuidanceAdapter::find_maneuver(std::uint16_t index) const {
  const ManeuverEntry& entry = maneuvers_[index % maneuvers_.size()];
  return entry.used && entry.index == index ? &entry : nullptr;
}

const RgdGuidanceAdapter::LaneEntry*
RgdGuidanceAdapter::find_lane(std::uint16_t index) const {
  const LaneEntry& entry = lanes_[index % lanes_.size()];
  return entry.used && entry.index == index ? &entry : nullptr;
}

RgdAdapterOutcome RgdGuidanceAdapter::handle_maneuver(
    const SessionToken& token, const std::uint8_t* payload, std::size_t size,
    std::uint64_t now_ms) {
  if (!session_.accepts_data(token)) {
    return outcome(RgdAdapterStatus::kIgnored, "stale or unready session");
  }
  bool seen[256] = {};
  std::string error;
  if (!validate_payload(payload, size, PayloadKind::kManeuver, seen, &error)) {
    return outcome(RgdAdapterStatus::kRejected, error.c_str());
  }
  if (!seen[0x0001] || !seen[0x0003]) {
    return outcome(RgdAdapterStatus::kRejected, "maneuver index/type missing");
  }

  rg_maneuver_t parsed;
  if (!rgd_parse_maneuver(payload, size, &parsed) || !parsed.have) {
    return outcome(RgdAdapterStatus::kRejected, "upstream maneuver parse failed");
  }
  ManeuverEntry entry;
  entry.used = true;
  entry.index = parsed.index;
  entry.apple_type = parsed.type;
  entry.driving_side = parsed.driving_side;
  entry.step_length_m = parsed.dist_between;
  entry.junction_type = parsed.junction_type;
  entry.exit_angle = parsed.exit_angle;
  for (int i = 0; i < parsed.angle_n && i < RG_MAX_ANGLES; ++i) {
    if (i > 0) entry.junction_angles.push_back(',');
    entry.junction_angles += std::to_string(parsed.angles[i]);
  }
  entry.description = parsed.desc;
  entry.after_road = parsed.after_road;
  std::size_t exit_info_len = 0;
  const std::uint8_t* exit_info_val =
      iap2_tlv_find(payload, size, 0x000du, &exit_info_len);
  if (exit_info_val != nullptr && exit_info_len > 0) {
    std::size_t len = exit_info_len;
    while (len > 0 && exit_info_val[len - 1] == 0) --len;
    entry.exit_info.assign(reinterpret_cast<const char*>(exit_info_val), len);
  } else {
    entry.exit_info = extract_exit_code_from_text(entry.description);
  }
  maneuvers_[entry.index % maneuvers_.size()] = entry;

  if (have_update_ && current_index_ == entry.index) {
    return render_current(now_ms);
  }
  return outcome(RgdAdapterStatus::kApplied, "maneuver cached without display fallback");
}

RgdAdapterOutcome RgdGuidanceAdapter::handle_lane(
    const SessionToken& token, const std::uint8_t* payload, std::size_t size,
    std::uint64_t now_ms) {
  if (!session_.accepts_data(token)) {
    return outcome(RgdAdapterStatus::kIgnored, "stale or unready session");
  }
  if (payload == nullptr) {
    return outcome(RgdAdapterStatus::kRejected, "null lane payload");
  }
  rg_laneinfo_t parsed;
  if (!rgd_parse_lane(payload, size, &parsed) || !parsed.have) {
    return outcome(RgdAdapterStatus::kRejected, "upstream lane parse failed");
  }
  std::string encoded;
  for (int i = 0; i < parsed.n && i < RG_MAX_LANES; ++i) {
    if (i > 0) encoded.push_back(';');
    const rg_lane_t& lane = parsed.lanes[i];
    encoded += std::to_string(lane.status);
    encoded.push_back('/');
    encoded += std::to_string(lane.highlight);
    encoded.push_back('/');
    for (int j = 0; j < lane.ang_n && j < RG_MAX_ANGLES; ++j) {
      if (j > 0) encoded.push_back(',');
      encoded += std::to_string(lane.ang[j]);
    }
  }
  LaneEntry entry;
  entry.used = true;
  entry.index = parsed.index;
  entry.encoded = encoded;
  lanes_[entry.index % lanes_.size()] = entry;

  if (have_update_ && has_lane_index_ && lane_showing_ &&
      current_lane_index_ == entry.index) {
    return render_current(now_ms);
  }
  return outcome(RgdAdapterStatus::kApplied, "lane guidance cached");
}

RgdAdapterOutcome RgdGuidanceAdapter::handle_update(
    const SessionToken& token, const std::uint8_t* payload, std::size_t size,
    std::uint64_t now_ms) {
  if (!session_.accepts_data(token)) {
    return outcome(RgdAdapterStatus::kIgnored, "stale or unready session");
  }
  bool seen[256] = {};
  std::string error;
  if (!validate_payload(payload, size, PayloadKind::kUpdate, seen, &error)) {
    return outcome(RgdAdapterStatus::kRejected, error.c_str());
  }

  rg_update_t parsed;
  if (!rgd_parse_update(payload, size, &parsed) || !parsed.have) {
    return outcome(RgdAdapterStatus::kRejected, "upstream update parse failed");
  }

  if (seen[0x0001]) {
    has_route_state_ = true;
    current_route_state_ = parsed.route_state;
  }
  if (!has_route_state_) {
    return outcome(RgdAdapterStatus::kRejected, "route state missing");
  }

  // RouteGuidanceState: 0=NoRouteSet, 1=Active, 2=Arrived, 3=Loading,
  // 4=Locating, 5=Rerouting, 6=ProceedToRoute.
  if (current_route_state_ == 0 ||
      (current_route_state_ == 2 && !seen[0x000d]) ||
      (seen[0x000e] && parsed.maneuver_count == 0)) {
    GuidanceUpdate ended;
    ended.at_ms = now_ms;
    ended.state = RouteState::kEnded;
    model_.update(ended);
    have_update_ = false;
    current_road_.clear();
    has_lane_index_ = false;
    lane_showing_ = false;
    current_lane_index_ = 0;
    // Keep maneuvers_[] and lanes_[] cached across transient popups so if
    // iOS resumes sending 0x5201 without resending 0x5202, HUD recovers.
    return outcome(RgdAdapterStatus::kApplied, "route ended");
  }

  if (current_route_state_ == 3 || current_route_state_ == 4) {
    GuidanceUpdate hold;
    hold.at_ms = now_ms;
    hold.state = current_route_state_ == 3 ? RouteState::kLoading
                                           : RouteState::kLocating;
    model_.update(hold);
    return outcome(RgdAdapterStatus::kApplied, "holding last maneuver during loading/locating");
  }

  if (seen[0x000c] && parsed.dist_units > 4) {
    return outcome(RgdAdapterStatus::kRejected, "unknown iAP2 distance unit");
  }

  // Delta-stateful 0x5201 merge: iOS frequently omits unchanged TLVs
  // (such as 0x0010/0x0012 lanes, 0x0003 road, or 0x000d maneuver list).
  if (seen[0x000d]) {
    current_index_ = parsed.cur_maneuver_idx;
    have_update_ = true;
  }
  if (seen[0x000a]) {
    current_distance_m_ = parsed.dist_to_maneuver;
  }
  if (seen[0x0003]) {
    current_road_ = parsed.road;
  }

  std::size_t lane_idx_len = 0;
  const std::uint8_t* lane_idx_val =
      iap2_tlv_find(payload, size, 0x0010u, &lane_idx_len);
  std::size_t lane_show_len = 0;
  const std::uint8_t* lane_show_val =
      iap2_tlv_find(payload, size, 0x0012u, &lane_show_len);
  if (lane_idx_val != nullptr && (lane_idx_len == 1 || lane_idx_len == 2)) {
    has_lane_index_ = true;
    current_lane_index_ = (lane_idx_len == 2)
                              ? rbe16(lane_idx_val)
                              : static_cast<std::uint16_t>(lane_idx_val[0]);
    if (lane_show_val != nullptr && lane_show_len == 1) {
      lane_showing_ = lane_show_val[0] != 0;
    } else {
      lane_showing_ = true;
    }
  } else if (lane_show_val != nullptr && lane_show_len == 1) {
    lane_showing_ = lane_show_val[0] != 0;
  }

  if (!have_update_) {
    return outcome(RgdAdapterStatus::kRejected, "active update missing maneuver index");
  }
  return render_current(now_ms);
}

RgdAdapterOutcome RgdGuidanceAdapter::render_current(std::uint64_t now_ms) {
  const ManeuverEntry* maneuver = find_maneuver(current_index_);
  if (maneuver == nullptr) {
    GuidanceUpdate waiting;
    waiting.at_ms = now_ms;
    waiting.state = RouteState::kActive;
    waiting.has_maneuver = false;
    model_.update(waiting);
    return outcome(RgdAdapterStatus::kApplied, "awaiting exact current maneuver");
  }

  GuidanceUpdate update;
  update.at_ms = now_ms;
  update.state = RouteState::kActive;
  update.has_maneuver = true;
  update.maneuver_index = maneuver->index;
  int exit_number = 0;
  const int aa_type = rgd_apple_to_aa_type(maneuver->apple_type,
                                           maneuver->driving_side, &exit_number);
  update.maneuver_type =
      is_toll_maneuver(maneuver->description, maneuver->after_road)
          ? 50U  // Dedicated toll booth icon
          : static_cast<std::uint32_t>(aa_type);
  update.distance_m = current_distance_m_;
  metric_text(current_distance_m_, &update.distance_text,
              &update.display_distance_unit);
  // Prefer the upcoming road to turn/exit onto (AfterManeuverRoadName),
  // falling back to current road and maneuver description only if absent.
  std::string base_road;
  if (!maneuver->after_road.empty()) {
    base_road = maneuver->after_road;
  } else if (!current_road_.empty()) {
    base_road = current_road_;
  } else {
    base_road = maneuver->description;
  }
  update.road = format_road_with_exit(base_road, maneuver->exit_info);
  update.left_hand_traffic = maneuver->driving_side == 1;
  update.roundabout_exit = static_cast<std::uint32_t>(exit_number);
  update.step_length_m = maneuver->step_length_m;
  update.junction_type = maneuver->junction_type;
  update.exit_angle = maneuver->exit_angle;
  update.junction_angles = maneuver->junction_angles;
  if (has_lane_index_ && lane_showing_) {
    const LaneEntry* lane = find_lane(current_lane_index_);
    if (lane != nullptr) {
      update.lanes = lane->encoded;
    }
  }

  if (current_index_ != 0xffffU) {
    const ManeuverEntry* next = find_maneuver(current_index_ + 1U);
    if (next != nullptr) {
      int next_exit = 0;
      update.has_next_maneuver = true;
      update.next_maneuver_type = static_cast<std::uint32_t>(
          rgd_apple_to_aa_type(next->apple_type, next->driving_side, &next_exit));
    }
  }
  model_.update(update);
  return outcome(RgdAdapterStatus::kApplied, "exact current maneuver rendered");
}

}  // namespace entryevo
