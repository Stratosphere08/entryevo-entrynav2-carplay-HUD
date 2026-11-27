#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "native_session_manager.h"
#include "native_subscription_pump.h"

namespace {

using entryevo::NativeSessionManager;
using entryevo::NativeSessionManagerSnapshot;
using entryevo::NativeStartCallLease;
using entryevo::NativeSubscriptionEvent;
using entryevo::NativeSubscriptionOutcome;
using entryevo::NativeSubscriptionPump;
using entryevo::SessionToken;

const std::uint16_t kComponent = 0x0f0e;
int failures = 0;

void check(bool condition, const std::string& name) {
  if (!condition) {
    ++failures;
    std::cerr << "FAIL: " << name << '\n';
  }
}

struct Signal {
  template <typename Predicate>
  bool wait(Predicate predicate) {
    std::unique_lock<std::mutex> lock(mutex);
    return changed.wait_for(lock, std::chrono::seconds(3), predicate);
  }

  void set(bool* value) {
    {
      std::lock_guard<std::mutex> lock(mutex);
      *value = true;
    }
    changed.notify_all();
  }

  std::mutex mutex;
  std::condition_variable changed;
};

struct FakeNative {
  std::mutex mutex;
  int start_calls = 0;
  std::vector<void*> started;
  std::vector<void*> released;
  int start_result = -7;
  bool block_start = false;
  bool start_entered = false;
  bool allow_start_return = false;
  Signal signal;

  int start(void* iap, std::uint16_t component) {
    check(component == kComponent, "component forwarded unchanged");
    {
      std::lock_guard<std::mutex> lock(mutex);
      ++start_calls;
      started.push_back(iap);
    }
    if (block_start) {
      signal.set(&start_entered);
      signal.wait([this] { return allow_start_return; });
    }
    return start_result;
  }

  void release(void* iap) {
    std::lock_guard<std::mutex> lock(mutex);
    released.push_back(iap);
  }

  std::vector<void*> released_copy() {
    std::lock_guard<std::mutex> lock(mutex);
    return released;
  }
};

std::unique_ptr<NativeSessionManager> manager(FakeNative* native) {
  return std::unique_ptr<NativeSessionManager>(new NativeSessionManager(
      [native](void* iap, std::uint16_t component) {
        return native->start(iap, component);
      },
      [native](void* iap) { native->release(iap); }));
}

SessionToken ready(NativeSessionManager* manager) {
  SessionToken token = manager->begin_identify();
  check(manager->mark_declaration_patched(token), "declaration marked");
  check(manager->mark_identify_accepted(token), "Identify acceptance marked");
  check(manager->mark_authentication_succeeded(token), "authentication marked");
  return token;
}

void createStatusAndNullOutputsFailClosed() {
  FakeNative native;
  std::unique_ptr<NativeSessionManager> sessions = manager(&native);
  int calls = 0;
  check(sessions->create_iap(nullptr, [&calls](void**) {
          ++calls;
          return 0;
        }) == 11 && calls == 0,
        "null output rejected without native call");

  void* out = reinterpret_cast<void*>(0x1234);
  check(sessions->create_iap(&out, [&calls](void** value) {
          ++calls;
          *value = reinterpret_cast<void*>(0xabcd);
          return 19;
        }) == 19 && calls == 1 && !sessions->snapshot().current.valid(),
        "native failure with nonnull output never registers");
  check(sessions->create_iap(&out, [](void** value) {
          *value = nullptr;
          return 0;
        }) == 0 && !sessions->snapshot().current.valid(),
        "success with null object never registers");
  check(sessions->create_iap(&out, [](void** value) {
          *value = reinterpret_cast<void*>(0x1111);
          return 0;
        }) == 0 && sessions->snapshot().current.valid(),
        "successful nonnull creation registers current generation");
  check(native.released_copy().empty(), "failures release no unrelated object");
}

void replacementAndIdentifyInvalidateOldLeases() {
  FakeNative native;
  std::unique_ptr<NativeSessionManager> sessions = manager(&native);
  void* first = nullptr;
  sessions->create_iap(&first, [](void** out) {
    *out = reinterpret_cast<void*>(0x1000);
    return 0;
  });
  const SessionToken old = ready(sessions.get());
  std::unique_ptr<NativeStartCallLease> lease = sessions->acquire_start_lease();
  check(lease && lease->session() == old && lease->can_subscribe(),
        "current ready lease acquired");

  void* second = nullptr;
  sessions->create_iap(&second, [](void** out) {
    *out = reinterpret_cast<void*>(0x2000);
    return 0;
  });
  check(!lease->can_subscribe() && lease->start_route_guidance(kComponent) == 11 &&
            !lease->mark_subscribed(),
        "old native lease cannot call or commit after replacement");
  check(native.released_copy().empty() && sessions->snapshot().active_leases == 1,
        "old object release deferred while lease is active");
  lease.reset();
  check(native.released_copy() == std::vector<void*>{first} &&
            sessions->snapshot().active_leases == 0,
        "old object released exactly once after final lease");

  const SessionToken before_identify = sessions->snapshot().current;
  std::unique_ptr<NativeStartCallLease> identify_lease =
      sessions->acquire_start_lease();
  const SessionToken after_identify = sessions->begin_identify();
  check(after_identify.valid() && after_identify != before_identify &&
            !identify_lease->can_subscribe() &&
            identify_lease->start_route_guidance(kComponent) == 11 &&
            !sessions->accepts_data(before_identify),
        "new Identify isolates old generation on same native object");
  identify_lease.reset();
  check(native.released_copy() == std::vector<void*>{first},
        "Identify generation change does not release live native object");
}

void pumpUsesRealManagerAndKeepsNativeResult() {
  FakeNative native;
  std::unique_ptr<NativeSessionManager> sessions = manager(&native);
  void* iap = nullptr;
  sessions->create_iap(&iap, [](void** out) {
    *out = reinterpret_cast<void*>(0x3456);
    return 0;
  });
  const SessionToken token = ready(sessions.get());
  NativeSubscriptionPump pump(
      [&sessions] { return sessions->acquire_start_lease(); }, kComponent, 100);
  const NativeSubscriptionOutcome outcome = pump.tick(10);
  check(outcome.event == NativeSubscriptionEvent::kCallReturned &&
            outcome.native_called && outcome.native_result == -7 &&
            outcome.token == token && native.start_calls == 1 &&
            native.started == std::vector<void*>{iap},
        "subscription pump drives leased native Start exactly once");
  check(sessions->snapshot().active_leases == 0 && native.released_copy().empty(),
        "returned call drops lease without releasing current object");
  check(pump.tick(1000).event == NativeSubscriptionEvent::kWaiting &&
            native.start_calls == 1,
        "committed session is not subscribed twice");
}

void teardownWaitsForInflightCallAndIsIdempotent() {
  FakeNative native;
  native.block_start = true;
  std::unique_ptr<NativeSessionManager> sessions = manager(&native);
  void* iap = nullptr;
  sessions->create_iap(&iap, [](void** out) {
    *out = reinterpret_cast<void*>(0x4567);
    return 0;
  });
  ready(sessions.get());
  std::unique_ptr<NativeStartCallLease> lease = sessions->acquire_start_lease();
  std::thread caller([&] {
    check(lease->start_route_guidance(kComponent) == -7,
          "inflight native call returns original result");
  });
  check(native.signal.wait([&native] { return native.start_entered; }),
        "blocked native call entered");
  std::atomic<bool> torn_down{false};
  std::thread teardown_thread([&] {
    sessions->teardown();
    torn_down = true;
  });
  std::this_thread::sleep_for(std::chrono::milliseconds(30));
  check(!torn_down.load() && native.released_copy().empty(),
        "teardown waits for native call and defers release");
  check(!sessions->acquire_start_lease() && !sessions->begin_identify().valid(),
        "teardown rejects new leases and generations");
  native.signal.set(&native.allow_start_return);
  caller.join();
  lease.reset();
  teardown_thread.join();
  sessions->teardown();
  check(torn_down.load() && native.released_copy() == std::vector<void*>{iap} &&
            sessions->snapshot().records == 0 &&
            sessions->snapshot().active_leases == 0 &&
            sessions->snapshot().released_objects == 1,
        "repeated teardown completes with one deferred release");
  void* out = nullptr;
  check(sessions->create_iap(&out, [](void** value) {
          *value = reinterpret_cast<void*>(0x9999);
          return 0;
        }) == 11 && native.released_copy().size() == 1,
        "create after teardown fails closed without native side effect");
}

void endRejectsOldTokenAndReleasesOnlyCurrent() {
  FakeNative native;
  std::unique_ptr<NativeSessionManager> sessions = manager(&native);
  void* first = nullptr;
  sessions->create_iap(&first, [](void** out) {
    *out = reinterpret_cast<void*>(0x5001);
    return 0;
  });
  const SessionToken old = sessions->snapshot().current;
  void* second = nullptr;
  sessions->create_iap(&second, [](void** out) {
    *out = reinterpret_cast<void*>(0x5002);
    return 0;
  });
  const SessionToken current = sessions->snapshot().current;
  check(!sessions->end(old) && sessions->snapshot().current == current,
        "old session cannot end new generation");
  check(sessions->end(current) && !sessions->snapshot().current.valid() &&
            native.released_copy() == std::vector<void*>{first, second},
        "ending current releases both retired objects once");
  check(!sessions->end(current), "ending an old ended token is idempotently rejected");
}

void destructorJoinsLifetimeBeforeManagerStorageDies() {
  FakeNative native;
  native.block_start = true;
  std::unique_ptr<NativeSessionManager> sessions = manager(&native);
  void* iap = nullptr;
  sessions->create_iap(&iap, [](void** out) {
    *out = reinterpret_cast<void*>(0x6001);
    return 0;
  });
  ready(sessions.get());
  std::unique_ptr<NativeStartCallLease> lease = sessions->acquire_start_lease();
  std::thread caller([&] { lease->start_route_guidance(kComponent); });
  native.signal.wait([&native] { return native.start_entered; });
  std::atomic<bool> destroyed{false};
  std::thread destroyer([&] {
    sessions.reset();
    destroyed = true;
  });
  std::this_thread::sleep_for(std::chrono::milliseconds(30));
  check(!destroyed.load(), "manager destructor waits for lease/native call");
  native.signal.set(&native.allow_start_return);
  caller.join();
  lease.reset();
  destroyer.join();
  check(destroyed.load() && native.released_copy() == std::vector<void*>{iap},
        "destructor completes after deferred native release");
}

}  // namespace

int main() {
  createStatusAndNullOutputsFailClosed();
  replacementAndIdentifyInvalidateOldLeases();
  pumpUsesRealManagerAndKeepsNativeResult();
  teardownWaitsForInflightCallAndIsIdempotent();
  endRejectsOldTokenAndReleasesOnlyCurrent();
  destructorJoinsLifetimeBeforeManagerStorageDies();
  if (failures != 0) {
    std::cerr << failures << " native session manager test(s) failed\n";
    return EXIT_FAILURE;
  }
  std::cout << "All native session manager lifetime tests passed\n";
  return EXIT_SUCCESS;
}
