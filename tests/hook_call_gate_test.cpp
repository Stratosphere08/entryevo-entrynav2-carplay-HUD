#include <atomic>
#include <chrono>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "hook_call_gate.h"

namespace {

int failures = 0;

void check(bool condition, const std::string& name) {
  if (!condition) {
    ++failures;
    std::cerr << "FAIL: " << name << '\n';
  }
}

void closeRejectsNewCallsAndWaitsForActiveHook() {
  entryevo::HookCallGateState state = ENTRYEVO_HOOK_CALL_GATE_INITIALIZER;
  std::unique_ptr<entryevo::HookCallLease> active(
      new entryevo::HookCallLease(&state));
  check(active->acquired() && entryevo::hook_call_gate_active_calls(&state) == 1,
        "initial hook acquires a lease");

  std::atomic<bool> close_returned(false);
  std::atomic<bool> candidate_stopped(false);
  std::thread closer([&] {
    entryevo::hook_call_gate_close_and_drain(&state);
    candidate_stopped = true;
    close_returned = true;
  });
  while (entryevo::hook_call_gate_accepting(&state)) {
    std::this_thread::yield();
  }

  entryevo::HookCallLease rejected(&state);
  check(!rejected.acquired(), "closing gate rejects a new Hook immediately");
  std::this_thread::sleep_for(std::chrono::milliseconds(30));
  check(!close_returned && !candidate_stopped &&
            entryevo::hook_call_gate_active_calls(&state) == 1,
        "candidate stop cannot begin while an old Hook is active");

  active.reset();
  closer.join();
  check(close_returned && candidate_stopped &&
            entryevo::hook_call_gate_active_calls(&state) == 0,
        "candidate stop proceeds only after the active Hook leaves");
  entryevo::hook_call_gate_close_and_drain(&state);
  check(!entryevo::hook_call_gate_accepting(&state),
        "repeated close is idempotent");
}

void exceptionReleasesLease() {
  entryevo::HookCallGateState state = ENTRYEVO_HOOK_CALL_GATE_INITIALIZER;
  try {
    entryevo::HookCallLease active(&state);
    check(active.acquired(), "exception test acquired its lease");
    throw 7;
  } catch (int value) {
    check(value == 7, "test exception reached its handler");
  }
  check(entryevo::hook_call_gate_active_calls(&state) == 0,
        "RAII drains a Hook even when integration throws");
  entryevo::hook_call_gate_close_and_drain(&state);
}

void concurrentHooksDrainWithoutOverRelease() {
  entryevo::HookCallGateState state = ENTRYEVO_HOOK_CALL_GATE_INITIALIZER;
  std::atomic<bool> start(false);
  std::atomic<std::size_t> acquisitions(0);
  std::vector<std::thread> callers;
  for (int thread = 0; thread < 8; ++thread) {
    callers.push_back(std::thread([&] {
      while (!start.load()) std::this_thread::yield();
      for (;;) {
        entryevo::HookCallLease active(&state);
        if (!active.acquired()) break;
        acquisitions.fetch_add(1);
        std::this_thread::yield();
      }
    }));
  }
  start = true;
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  entryevo::hook_call_gate_close_and_drain(&state);
  for (std::thread& caller : callers) caller.join();
  check(acquisitions.load() > 0, "stress test executed real concurrent leases");
  check(entryevo::hook_call_gate_active_calls(&state) == 0 &&
            !entryevo::hook_call_gate_accepting(&state),
        "concurrent shutdown leaves no active or newly admitted Hook");
}

}  // namespace

int main() {
  closeRejectsNewCallsAndWaitsForActiveHook();
  exceptionReleasesLease();
  concurrentHooksDrainWithoutOverRelease();
  if (failures != 0) return 1;
  std::cout << "PASS Hook close/drain and concurrent lifecycle\n";
  return 0;
}
