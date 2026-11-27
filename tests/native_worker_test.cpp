#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>

#include "joinable_native_worker.h"
#include "native_subscription_pump.h"

namespace {

using entryevo::AcquisitionSession;
using entryevo::JoinableNativeWorker;
using entryevo::NativeStartCallLease;
using entryevo::NativeSubscriptionEvent;
using entryevo::NativeSubscriptionOutcome;
using entryevo::NativeSubscriptionPump;
using entryevo::NativeTickAction;
using entryevo::SessionToken;

const std::uint16_t kComponent = 0x0f0e;
int failures = 0;

void check(bool condition, const std::string& name) {
  if (!condition) {
    ++failures;
    std::cerr << "FAIL: " << name << '\n';
  }
}

struct FakeNativeSession {
  AcquisitionSession policy;
  SessionToken native_token;
  int acquisitions = 0;
  int calls = 0;
  int live_leases = 0;
  int maximum_live_leases = 0;
  int reconnect_requests = 0;
  std::uint16_t last_component = 0;
  int native_result = 0;
  bool offer_lease = true;
  bool reconnect_during_call = false;

  SessionToken begin() {
    native_token = policy.begin_identify();
    return native_token;
  }

  void ready() {
    policy.mark_declaration_patched(native_token);
    policy.mark_identify_accepted(native_token);
    policy.mark_authentication_succeeded(native_token);
  }
};

class FakeLease : public NativeStartCallLease {
 public:
  explicit FakeLease(FakeNativeSession& native)
      : native_(native), token_(native.native_token) {
    ++native_.live_leases;
    if (native_.live_leases > native_.maximum_live_leases) {
      native_.maximum_live_leases = native_.live_leases;
    }
  }

  ~FakeLease() override { --native_.live_leases; }

  SessionToken session() const override { return token_; }

  bool can_subscribe() const override {
    return token_ == native_.native_token && native_.policy.can_subscribe(token_);
  }

  int start_route_guidance(std::uint16_t component_id) override {
    ++native_.calls;
    native_.last_component = component_id;
    if (native_.reconnect_during_call) {
      native_.reconnect_during_call = false;
      ++native_.reconnect_requests;
      // The old native object remains alive because this lease still exists.
      native_.begin();
    }
    return native_.native_result;
  }

  bool mark_subscribed() override {
    return token_ == native_.native_token && native_.policy.mark_subscribed(token_);
  }

 private:
  FakeNativeSession& native_;
  SessionToken token_;
};

std::unique_ptr<NativeStartCallLease> acquire(FakeNativeSession& native) {
  ++native.acquisitions;
  if (!native.offer_lease) return std::unique_ptr<NativeStartCallLease>();
  return std::unique_ptr<NativeStartCallLease>(new FakeLease(native));
}

void invalidPumpsFailClosed() {
  NativeSubscriptionPump missing_acquire(
      entryevo::AcquireNativeStartCallLease(), kComponent, 100);
  check(!missing_acquire.valid() &&
            missing_acquire.tick(0).event == NativeSubscriptionEvent::kRejected,
        "missing lease provider rejected");
  FakeNativeSession native;
  NativeSubscriptionPump zero_component(
      [&native] { return acquire(native); }, 0, 100);
  NativeSubscriptionPump zero_delay(
      [&native] { return acquire(native); }, kComponent, 0);
  check(!zero_component.valid() && !zero_delay.valid() &&
            zero_component.tick(0).event == NativeSubscriptionEvent::kRejected &&
            zero_delay.tick(0).event == NativeSubscriptionEvent::kRejected,
        "zero component and zero retry delay rejected");
  check(native.calls == 0 && native.acquisitions == 0,
        "invalid pumps never acquire or call native objects");
}

void backoffBoundsLeaseAcquisition() {
  FakeNativeSession native;
  native.begin();
  native.offer_lease = false;
  NativeSubscriptionPump pump([&native] { return acquire(native); }, kComponent, 100);
  check(pump.tick(10).event == NativeSubscriptionEvent::kWaiting &&
            native.acquisitions == 1,
        "missing lease enters backoff");
  check(pump.tick(109).event == NativeSubscriptionEvent::kBackoff &&
            native.acquisitions == 1,
        "backoff avoids repeated native acquisition");
  native.offer_lease = true;
  check(pump.tick(110).event == NativeSubscriptionEvent::kWaiting &&
            native.acquisitions == 2 && native.calls == 0,
        "unready session acquires after backoff without calling Start");

  NativeSubscriptionPump overflow([&native] { return acquire(native); },
                                  kComponent, 10);
  native.offer_lease = false;
  const std::uint64_t maximum = std::numeric_limits<std::uint64_t>::max();
  overflow.tick(maximum - 5);
  check(overflow.tick(maximum - 1).event == NativeSubscriptionEvent::kBackoff,
        "retry deadline saturates instead of wrapping");
}

void returnedCallIsMarkedOnlyOnce() {
  FakeNativeSession native;
  native.begin();
  native.ready();
  native.native_result = -7;
  NativeSubscriptionPump pump([&native] { return acquire(native); },
                              kComponent, 100);
  const NativeSubscriptionOutcome outcome = pump.tick(0);
  check(outcome.event == NativeSubscriptionEvent::kCallReturned &&
            outcome.native_called && outcome.native_result == -7 &&
            outcome.token == native.native_token && native.calls == 1 &&
            native.last_component == kComponent,
        "native return value preserved and generation marked");
  check(native.live_leases == 0 && native.maximum_live_leases == 1,
        "lease released immediately after native call");
  check(pump.tick(1000).event == NativeSubscriptionEvent::kWaiting &&
            native.calls == 1 && native.acquisitions == 2,
        "subscribed generation never calls Start twice");
}

void reconnectDuringCallCannotMarkOldGeneration() {
  FakeNativeSession native;
  native.begin();
  native.ready();
  native.reconnect_during_call = true;
  NativeSubscriptionPump pump([&native] { return acquire(native); },
                              kComponent, 100);
  const SessionToken old = native.native_token;
  const NativeSubscriptionOutcome first = pump.tick(0);
  check(first.event == NativeSubscriptionEvent::kSessionChanged &&
            first.token == old && first.token != native.native_token &&
            native.reconnect_requests == 1 && native.calls == 1 &&
            native.live_leases == 0,
        "reconnect during native call fails generation commit and releases old lease");
  check(!native.policy.can_subscribe(old),
        "old generation cannot subscribe after reconnect");

  native.ready();
  const NativeSubscriptionOutcome second = pump.tick(100);
  check(second.event == NativeSubscriptionEvent::kCallReturned &&
            second.token == native.native_token && native.calls == 2 &&
            native.maximum_live_leases == 1 && native.live_leases == 0,
        "new ready generation uses a fresh lease after backoff");
}

class Signal {
 public:
  template <typename Predicate>
  bool waitFor(Predicate predicate, std::chrono::milliseconds timeout) {
    std::unique_lock<std::mutex> lock(mutex_);
    return condition_.wait_for(lock, timeout, predicate);
  }

  void set(bool* flag) {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      *flag = true;
    }
    condition_.notify_all();
  }

  template <typename Predicate>
  void notify(Predicate predicate) {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      predicate();
    }
    condition_.notify_all();
  }

  std::mutex mutex_;
  std::condition_variable condition_;
};

void stopWakesLongWaitAndSupportsRestart() {
  Signal signal;
  bool entered = false;
  std::atomic<int> ticks{0};
  JoinableNativeWorker worker([&] {
    ++ticks;
    signal.set(&entered);
    return NativeTickAction::kContinue;
  });
  check(worker.start(std::chrono::milliseconds(3600000)),
        "worker starts with one-hour wait");
  check(signal.waitFor([&] { return entered; }, std::chrono::milliseconds(2000)),
        "worker entered first tick");
  check(!worker.start(std::chrono::milliseconds(1)),
        "second start while running rejected");
  worker.request_stop();
  check(worker.join(), "stop wakes long wait and join succeeds");
  const entryevo::NativeWorkerSnapshot stopped = worker.snapshot();
  check(stopped.started && stopped.stop_requested && stopped.exited &&
            !stopped.running && !stopped.callback_failed && stopped.tick_count == 1,
        "joined worker has clean stopped state");

  entered = false;
  check(worker.start(std::chrono::milliseconds(3600000)),
        "worker restarts after previous thread joined");
  check(signal.waitFor([&] { return entered; }, std::chrono::milliseconds(2000)),
        "restarted worker entered tick");
  worker.request_stop();
  check(worker.join() && worker.join(), "join is idempotent");
  check(ticks.load() == 2, "restart creates exactly one new tick");
}

void joinWaitsForInflightNativeCall() {
  Signal signal;
  bool entered = false;
  bool release = false;
  std::atomic<int> ticks{0};
  JoinableNativeWorker worker([&] {
    ++ticks;
    signal.set(&entered);
    signal.waitFor([&] { return release; }, std::chrono::milliseconds(5000));
    return NativeTickAction::kContinue;
  });
  worker.start(std::chrono::milliseconds(1));
  check(signal.waitFor([&] { return entered; }, std::chrono::milliseconds(2000)),
        "inflight native fake call entered");
  worker.request_stop();
  std::atomic<bool> joined{false};
  std::thread joiner([&] {
    worker.join();
    joined = true;
  });
  std::this_thread::sleep_for(std::chrono::milliseconds(30));
  check(!joined.load() && worker.snapshot().running,
        "join waits rather than abandoning inflight native call");
  signal.set(&release);
  joiner.join();
  check(joined.load() && ticks.load() == 1 && !worker.snapshot().running &&
            worker.snapshot().exited,
        "inflight call returns once and no further tick starts");
}

void callbackStopFailureSelfJoinAndInvalidStartAreSafe() {
  {
    JoinableNativeWorker worker([] { return NativeTickAction::kStop; });
    check(worker.start(std::chrono::milliseconds(3600000)) && worker.join(),
          "callback-requested stop joins");
    check(worker.snapshot().exited && worker.snapshot().tick_count == 1,
          "callback stop exits after one tick");
  }
  {
    JoinableNativeWorker worker([]() -> NativeTickAction {
      throw std::runtime_error("synthetic native failure");
    });
    check(worker.start(std::chrono::milliseconds(1)) && worker.join(),
          "callback exception contained and thread joined");
    check(worker.snapshot().callback_failed && worker.snapshot().exited &&
              !worker.snapshot().running,
          "callback failure recorded without escaping thread");
  }
  {
    bool self_join_result = true;
    JoinableNativeWorker* self = nullptr;
    JoinableNativeWorker worker([&] {
      self_join_result = self->join();
      return NativeTickAction::kStop;
    });
    self = &worker;
    check(worker.start(std::chrono::milliseconds(1)) && worker.join() &&
              !self_join_result,
          "self-join refused without deadlock");
  }
  {
    JoinableNativeWorker empty{JoinableNativeWorker::Tick()};
    check(!empty.start(std::chrono::milliseconds(1)) && empty.join(),
          "empty callback start rejected without thread");
    JoinableNativeWorker worker([] { return NativeTickAction::kContinue; });
    check(!worker.start(std::chrono::milliseconds(0)) &&
              !worker.start(std::chrono::milliseconds(-1)) && worker.join(),
          "nonpositive periods rejected without thread");
  }
}

void destructorStopsAndJoinsLongWait() {
  Signal signal;
  bool entered = false;
  std::unique_ptr<JoinableNativeWorker> worker(new JoinableNativeWorker([&] {
    signal.set(&entered);
    return NativeTickAction::kContinue;
  }));
  check(worker->start(std::chrono::milliseconds(3600000)),
        "destructor test worker started");
  check(signal.waitFor([&] { return entered; }, std::chrono::milliseconds(2000)),
        "destructor test tick entered");
  const std::chrono::steady_clock::time_point before =
      std::chrono::steady_clock::now();
  worker.reset();
  const std::chrono::milliseconds elapsed =
      std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::steady_clock::now() - before);
  check(elapsed < std::chrono::milliseconds(2000),
        "destructor wakes and joins instead of detaching");
}

}  // namespace

int main() {
  invalidPumpsFailClosed();
  backoffBoundsLeaseAcquisition();
  returnedCallIsMarkedOnlyOnce();
  reconnectDuringCallCannotMarkOldGeneration();
  stopWakesLongWaitAndSupportsRestart();
  joinWaitsForInflightNativeCall();
  callbackStopFailureSelfJoinAndInvalidStartAreSafe();
  destructorStopsAndJoinsLongWait();
  if (failures != 0) {
    std::cerr << failures << " native worker/subscription test(s) failed\n";
    return EXIT_FAILURE;
  }
  std::cout << "All joinable worker and native subscription lease tests passed\n";
  return EXIT_SUCCESS;
}
