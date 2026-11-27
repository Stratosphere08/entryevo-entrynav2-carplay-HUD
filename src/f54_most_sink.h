#ifndef ENTRYEVO_F54_MOST_SINK_H
#define ENTRYEVO_F54_MOST_SINK_H

#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>

#include "f54_most_controller.h"

namespace entryevo {

// Thread boundary between Cinemo and vmostd. emit() only stores the newest
// frame and returns whether it was queued; it never means that HUD drawing was
// acknowledged. The worker exclusively owns transport and controller.
class F54MostSink : public F54FrameSink {
 public:
  explicit F54MostSink(std::unique_ptr<VmostTransport> transport);
  ~F54MostSink() override;

  F54MostSink(const F54MostSink&) = delete;
  F54MostSink& operator=(const F54MostSink&) = delete;

  bool emit(const F54DisplayFrame& frame) override;
  F54LayoutDecision layout() const;
  bool worker_running() const;
  bool drawn() const;
  bool failed() const;
  void stop();

 private:
  void run();

  std::unique_ptr<VmostTransport> transport_;
  mutable std::mutex mutex_;
  std::condition_variable wake_;
  std::thread worker_;
  bool started_ = false;
  bool running_ = false;
  bool stop_requested_ = false;
  bool failed_ = false;
  bool drawn_ = false;
  bool have_pending_ = false;
  F54DisplayFrame pending_;
  F54LayoutDecision layout_;
};

}  // namespace entryevo

#endif
