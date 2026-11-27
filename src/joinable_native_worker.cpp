#include "joinable_native_worker.h"

#include <utility>

namespace entryevo {
namespace {

// Self-join detection must not acquire lifecycle_mutex_: another thread may be
// holding that mutex while it joins this very worker.
thread_local JoinableNativeWorker* active_worker = nullptr;

}  // namespace

JoinableNativeWorker::JoinableNativeWorker(Tick tick) : tick_(std::move(tick)) {}

JoinableNativeWorker::~JoinableNativeWorker() {
  request_stop();
  join();
}

bool JoinableNativeWorker::start(std::chrono::milliseconds period) {
  if (!tick_ || period.count() <= 0) {
    return false;
  }
  std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
  if (thread_.joinable()) {
    return false;
  }
  {
    std::lock_guard<std::mutex> state_lock(state_mutex_);
    if (running_) {
      return false;
    }
    started_ = true;
    running_ = true;
    stop_requested_ = false;
    exited_ = false;
    callback_failed_ = false;
    tick_count_ = 0;
  }
  try {
    thread_ = std::thread(&JoinableNativeWorker::run, this, period);
  } catch (...) {
    std::lock_guard<std::mutex> state_lock(state_mutex_);
    running_ = false;
    exited_ = true;
    callback_failed_ = true;
    return false;
  }
  return true;
}

void JoinableNativeWorker::request_stop() {
  {
    std::lock_guard<std::mutex> state_lock(state_mutex_);
    stop_requested_ = true;
  }
  wake_.notify_all();
}

bool JoinableNativeWorker::join() {
  if (active_worker == this) {
    return false;
  }
  std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
  if (!thread_.joinable()) {
    return true;
  }
  thread_.join();
  return true;
}

NativeWorkerSnapshot JoinableNativeWorker::snapshot() const {
  std::lock_guard<std::mutex> state_lock(state_mutex_);
  NativeWorkerSnapshot result;
  result.started = started_;
  result.running = running_;
  result.stop_requested = stop_requested_;
  result.exited = exited_;
  result.callback_failed = callback_failed_;
  result.tick_count = tick_count_;
  return result;
}

void JoinableNativeWorker::run(std::chrono::milliseconds period) {
  active_worker = this;
  for (;;) {
    {
      std::lock_guard<std::mutex> state_lock(state_mutex_);
      if (stop_requested_) {
        break;
      }
      ++tick_count_;
    }

    NativeTickAction action = NativeTickAction::kStop;
    try {
      action = tick_();
    } catch (...) {
      std::lock_guard<std::mutex> state_lock(state_mutex_);
      callback_failed_ = true;
      break;
    }

    std::unique_lock<std::mutex> state_lock(state_mutex_);
    if (action == NativeTickAction::kStop || stop_requested_) {
      break;
    }
    wake_.wait_for(state_lock, period, [this] { return stop_requested_; });
  }

  {
    std::lock_guard<std::mutex> state_lock(state_mutex_);
    running_ = false;
    exited_ = true;
  }
  wake_.notify_all();
  active_worker = nullptr;
}

}  // namespace entryevo
