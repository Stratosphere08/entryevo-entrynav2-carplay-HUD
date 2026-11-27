#ifndef ENTRYEVO_JOINABLE_NATIVE_WORKER_H
#define ENTRYEVO_JOINABLE_NATIVE_WORKER_H

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <thread>

namespace entryevo {

enum class NativeTickAction {
  kContinue,
  kStop,
};

struct NativeWorkerSnapshot {
  bool started = false;
  bool running = false;
  bool stop_requested = false;
  bool exited = false;
  bool callback_failed = false;
  std::uint64_t tick_count = 0;
};

// A one-thread, joinable replacement for a detached native polling worker.
// request_stop() wakes timed waits but does not cancel a native call already in
// progress. join() waits for that call and the tick to return. No native object
// pointer is stored here; each tick must acquire its own lifetime lease.
class JoinableNativeWorker {
 public:
  using Tick = std::function<NativeTickAction()>;

  explicit JoinableNativeWorker(Tick tick);
  ~JoinableNativeWorker();

  JoinableNativeWorker(const JoinableNativeWorker&) = delete;
  JoinableNativeWorker& operator=(const JoinableNativeWorker&) = delete;

  // A worker can be started again only after the previous thread was joined.
  bool start(std::chrono::milliseconds period);
  void request_stop();

  // Returns false only for an attempted self-join. An absent or already joined
  // thread is considered joined. Destruction always requests stop and joins.
  bool join();

  NativeWorkerSnapshot snapshot() const;

 private:
  void run(std::chrono::milliseconds period);

  Tick tick_;
  mutable std::mutex lifecycle_mutex_;
  mutable std::mutex state_mutex_;
  std::condition_variable wake_;
  std::thread thread_;
  bool started_ = false;
  bool running_ = false;
  bool stop_requested_ = false;
  bool exited_ = false;
  bool callback_failed_ = false;
  std::uint64_t tick_count_ = 0;
};

}  // namespace entryevo

#endif
