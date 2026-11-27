// Loopback process boundary reference: nivanikov/EntryNav2-CarPlay-Cluster.
// Required Notice: Copyright (c) 2026 nivanikov - EntryNav2 CarPlay Cluster

#include "entryevo_guidance_udp.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <climits>
#include <cstring>
#include <limits>

namespace entryevo {

bool guidance_datagram_from_frame(const F54DisplayFrame& frame,
                                  GuidanceDatagram* datagram) {
  if (datagram == nullptr ||
      frame.guidance.maneuver_type >
          static_cast<std::uint32_t>(INT_MAX) ||
      frame.guidance.display_distance_unit > 255 ||
      frame.guidance.roundabout_exit > static_cast<std::uint32_t>(INT_MAX) ||
      frame.guidance.next_maneuver_type >
          static_cast<std::uint32_t>(INT_MAX)) {
    return false;
  }
  GuidanceDatagram converted;
  converted.guiding = frame.kind == F54FrameKind::kGuidance;
  converted.maneuver_type =
      static_cast<int>(frame.guidance.maneuver_type);
  converted.distance_unit =
      static_cast<int>(frame.guidance.display_distance_unit);
  converted.distance_m = frame.guidance.distance_m;
  converted.distance_text = frame.guidance.distance_text;
  converted.road = frame.guidance.road;
  converted.roundabout_exit =
      static_cast<int>(frame.guidance.roundabout_exit);
  converted.lanes = frame.guidance.lanes;
  converted.step_length_m = frame.guidance.step_length_m;
  converted.junction_type = frame.guidance.junction_type;
  converted.exit_angle = frame.guidance.exit_angle;
  converted.junction_angles = frame.guidance.junction_angles;
  if (frame.guidance.has_next_maneuver) {
    converted.next_maneuver_type =
        static_cast<int>(frame.guidance.next_maneuver_type);
  }
  if (frame.kind == F54FrameKind::kClear) {
    converted = GuidanceDatagram{};
  }
  *datagram = converted;
  return true;
}

bool guidance_view_from_datagram(const GuidanceDatagram& datagram,
                                 std::uint64_t now_ms, GuidanceView* view) {
  const std::int64_t maximum =
      static_cast<std::int64_t>(std::numeric_limits<std::uint32_t>::max());
  if (view == nullptr || datagram.maneuver_type < 0 ||
      datagram.distance_unit < 0 || datagram.distance_unit > 255 ||
      datagram.distance_m < 0 || datagram.distance_m > maximum ||
      datagram.roundabout_exit < 0 ||
      static_cast<std::int64_t>(datagram.roundabout_exit) > maximum ||
      datagram.next_maneuver_type < -1 ||
      static_cast<std::int64_t>(datagram.next_maneuver_type) > maximum) {
    return false;
  }
  GuidanceView converted;
  converted.visible = datagram.guiding;
  converted.maneuver.at_ms = now_ms;
  converted.maneuver.state =
      datagram.guiding ? RouteState::kActive : RouteState::kEnded;
  converted.maneuver.has_maneuver = datagram.guiding;
  converted.maneuver.maneuver_type =
      static_cast<std::uint32_t>(datagram.maneuver_type);
  converted.maneuver.distance_m =
      static_cast<std::uint32_t>(datagram.distance_m);
  converted.maneuver.distance_text = datagram.distance_text;
  converted.maneuver.display_distance_unit =
      static_cast<std::uint32_t>(datagram.distance_unit);
  converted.maneuver.road = datagram.road;
  converted.maneuver.roundabout_exit =
      static_cast<std::uint32_t>(datagram.roundabout_exit);
  converted.maneuver.lanes = datagram.lanes;
  converted.maneuver.step_length_m =
      datagram.step_length_m > 0
          ? static_cast<std::uint32_t>(datagram.step_length_m)
          : 0U;
  converted.maneuver.junction_type =
      static_cast<std::uint8_t>(datagram.junction_type);
  converted.maneuver.exit_angle =
      static_cast<std::int16_t>(datagram.exit_angle);
  converted.maneuver.junction_angles = datagram.junction_angles;
  converted.maneuver.has_next_maneuver = datagram.next_maneuver_type >= 0;
  converted.maneuver.next_maneuver_type =
      datagram.next_maneuver_type >= 0
          ? static_cast<std::uint32_t>(datagram.next_maneuver_type)
          : 0;
  *view = converted;
  return true;
}

EntryEvoGuidanceUdpSink::EntryEvoGuidanceUdpSink(std::uint16_t port)
    : port_(port) {
  socket_ = socket(AF_INET, SOCK_DGRAM, 0);
  if (socket_ < 0) {
    error_ = "UDP socket errno=" + std::to_string(errno);
    return;
  }
  const int flags = fcntl(socket_, F_GETFL, 0);
  if (flags < 0 || fcntl(socket_, F_SETFL, flags | O_NONBLOCK) < 0) {
    error_ = "UDP nonblocking setup errno=" + std::to_string(errno);
    stop();
  }
}

EntryEvoGuidanceUdpSink::~EntryEvoGuidanceUdpSink() { stop(); }

F54LayoutDecision EntryEvoGuidanceUdpSink::layout() const {
  F54LayoutDecision result;
  result.output_enabled = socket_ >= 0;
  result.reason = socket_ >= 0 ? "loopback UDP guidance forwarding"
                               : "loopback UDP socket unavailable";
  return result;
}

bool EntryEvoGuidanceUdpSink::emit(const F54DisplayFrame& frame) {
  if (socket_ < 0) return false;
  GuidanceDatagram datagram;
  if (!guidance_datagram_from_frame(frame, &datagram)) return false;
  const EncodedDatagram encoded = encode_guidance_datagram(datagram, 1400);
  if (!encoded.valid || encoded.bytes.empty()) return false;

  sockaddr_in destination;
  std::memset(&destination, 0, sizeof(destination));
  destination.sin_family = AF_INET;
  destination.sin_port = htons(port_);
  destination.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  const ssize_t sent = sendto(socket_, encoded.bytes.data(), encoded.bytes.size(),
                              0, reinterpret_cast<const sockaddr*>(&destination),
                              sizeof(destination));
  if (sent != static_cast<ssize_t>(encoded.bytes.size())) {
    error_ = "UDP send errno=" + std::to_string(errno);
    return false;
  }
  return true;
}

void EntryEvoGuidanceUdpSink::stop() {
  if (socket_ >= 0) close(socket_);
  socket_ = -1;
}

}  // namespace entryevo
