#ifndef ENTRYEVO_HOOK_CALL_GATE_H
#define ENTRYEVO_HOOK_CALL_GATE_H

#include <pthread.h>

#include <cstddef>

namespace entryevo {

// Plain pthread state permits static initialization without a global C++ ctor.
// A lease covers only candidate integration, never the original Cinemo call.
struct HookCallGateState {
  pthread_mutex_t mutex;
  pthread_cond_t drained;
  std::size_t active_calls;
  bool accepting;
};

#define ENTRYEVO_HOOK_CALL_GATE_INITIALIZER \
  { PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER, 0, true }

bool hook_call_gate_enter(HookCallGateState* state);
void hook_call_gate_leave(HookCallGateState* state);
void hook_call_gate_close_and_drain(HookCallGateState* state);
bool hook_call_gate_accepting(HookCallGateState* state);
std::size_t hook_call_gate_active_calls(HookCallGateState* state);

class HookCallLease {
 public:
  explicit HookCallLease(HookCallGateState* state);
  ~HookCallLease();

  HookCallLease(const HookCallLease&) = delete;
  HookCallLease& operator=(const HookCallLease&) = delete;

  bool acquired() const { return acquired_; }

 private:
  HookCallGateState* state_;
  bool acquired_;
};

}  // namespace entryevo

#endif
