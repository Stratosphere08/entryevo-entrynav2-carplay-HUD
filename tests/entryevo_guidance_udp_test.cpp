#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cstdlib>
#include <cstring>
#include <iostream>
#include <limits>
#include <string>

#include "entryevo_guidance_udp.h"

namespace {

int failures = 0;
void check(bool condition, const char* name) {
  if (!condition) {
    ++failures;
    std::cerr << "FAIL: " << name << '\n';
  }
}

entryevo::F54DisplayFrame guidance() {
  entryevo::F54DisplayFrame frame;
  frame.kind = entryevo::F54FrameKind::kGuidance;
  frame.generation = 4;
  frame.guidance.has_maneuver = true;
  frame.guidance.maneuver_type = 6;
  frame.guidance.distance_m = 450;
  frame.guidance.distance_text = "450";
  frame.guidance.display_distance_unit = 1;
  frame.guidance.road = "Test Road";
  frame.guidance.roundabout_exit = 2;
  frame.guidance.has_next_maneuver = true;
  frame.guidance.next_maneuver_type = 1;
  return frame;
}

void conversions() {
  entryevo::GuidanceDatagram datagram;
  check(entryevo::guidance_datagram_from_frame(guidance(), &datagram) &&
            datagram.guiding && datagram.maneuver_type == 6 &&
            datagram.distance_m == 450 && datagram.distance_text == "450" &&
            datagram.road == "Test Road" && datagram.roundabout_exit == 2 &&
            datagram.next_maneuver_type == 1,
        "display frame converts without losing guidance fields");
  entryevo::GuidanceView view;
  check(entryevo::guidance_view_from_datagram(datagram, 123, &view) &&
            view.visible && view.maneuver.at_ms == 123 &&
            view.maneuver.has_maneuver && view.maneuver.distance_m == 450 &&
            view.maneuver.next_maneuver_type == 1,
        "datagram reconstructs the forwarder display view");

  entryevo::F54DisplayFrame clear = guidance();
  clear.kind = entryevo::F54FrameKind::kClear;
  check(entryevo::guidance_datagram_from_frame(clear, &datagram) &&
            !datagram.guiding && datagram.road.empty() &&
            datagram.distance_text.empty(),
        "clear datagram carries no stale route content");
  check(entryevo::guidance_view_from_datagram(datagram, 124, &view) &&
            !view.visible && view.maneuver.state == entryevo::RouteState::kEnded,
        "clear datagram produces an ended view");

  datagram.distance_m =
      static_cast<std::int64_t>(std::numeric_limits<std::uint32_t>::max()) + 1;
  check(!entryevo::guidance_view_from_datagram(datagram, 125, &view),
        "out-of-range distance is rejected");
}

void loopback() {
  const int receiver = socket(AF_INET, SOCK_DGRAM, 0);
  check(receiver >= 0, "receiver socket created");
  if (receiver < 0) return;
  sockaddr_in address;
  std::memset(&address, 0, sizeof(address));
  address.sin_family = AF_INET;
  address.sin_port = 0;
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  check(bind(receiver, reinterpret_cast<const sockaddr*>(&address),
             sizeof(address)) == 0,
        "receiver bound to loopback");
  socklen_t address_size = sizeof(address);
  check(getsockname(receiver, reinterpret_cast<sockaddr*>(&address),
                    &address_size) == 0 && ntohs(address.sin_port) != 0,
        "receiver ephemeral port obtained");

  {
    entryevo::EntryEvoGuidanceUdpSink sink(ntohs(address.sin_port));
    check(sink.layout().output_enabled, "UDP sink starts ready");
    check(sink.emit(guidance()), "guidance datagram sent");
    pollfd input;
    input.fd = receiver;
    input.events = POLLIN;
    input.revents = 0;
    check(poll(&input, 1, 1000) == 1, "loopback datagram arrived");
    char bytes[1401];
    const ssize_t count = recv(receiver, bytes, sizeof(bytes), 0);
    entryevo::GuidanceDatagram decoded;
    check(count > 0 && entryevo::decode_guidance_datagram(
                           std::string(bytes, static_cast<std::size_t>(count)),
                           &decoded) &&
              decoded.guiding && decoded.road == "Test Road",
          "received datagram passes the strict decoder");
    sink.stop();
    check(!sink.emit(guidance()) && !sink.layout().output_enabled,
          "stopped UDP sink rejects later output");
  }
  close(receiver);
}

}  // namespace

int main() {
  conversions();
  loopback();
  if (failures == 0) {
    std::cout << "PASS EntryEvo loopback guidance forwarding\n";
  }
  return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
