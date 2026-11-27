#ifndef ENTRYEVO_GUIDANCE_UDP_H
#define ENTRYEVO_GUIDANCE_UDP_H

#include <cstdint>
#include <string>

#include "f54_hud.h"
#include "guidance_datagram.h"

namespace entryevo {

const std::uint16_t kEntryEvoGuidanceUdpPort = 42042;

// Conversion between the validated display model and the existing bounded
// loopback datagram. No road text is logged by either side of the boundary.
bool guidance_datagram_from_frame(const F54DisplayFrame& frame,
                                  GuidanceDatagram* datagram);
bool guidance_view_from_datagram(const GuidanceDatagram& datagram,
                                 std::uint64_t now_ms, GuidanceView* view);

// CARPLAY-side endpoint from the EntryNav2 architecture. It only sends to
// 127.0.0.1:42042; it never loads libvmostclient or talks to vmostd.
class EntryEvoGuidanceUdpSink : public F54FrameSink {
 public:
  explicit EntryEvoGuidanceUdpSink(
      std::uint16_t port = kEntryEvoGuidanceUdpPort);
  ~EntryEvoGuidanceUdpSink() override;

  bool emit(const F54DisplayFrame& frame) override;
  F54LayoutDecision layout() const;
  const std::string& error() const { return error_; }
  void stop();

 private:
  int socket_ = -1;
  std::uint16_t port_;
  std::string error_;
};

}  // namespace entryevo

#endif
