#include "hook_call_gate.h"

namespace entryevo {

bool hook_call_gate_enter(HookCallGateState* state) {
  if (state == nullptr) return false;
  pthread_mutex_lock(&state->mutex);
  const bool acquired = state->accepting;
  if (acquired) ++state->active_calls;
  pthread_mutex_unlock(&state->mutex);
  return acquired;
}

void hook_call_gate_leave(HookCallGateState* state) {
  if (state == nullptr) return;
  pthread_mutex_lock(&state->mutex);
  if (state->active_calls > 0) {
    --state->active_calls;
    if (state->active_calls == 0) pthread_cond_broadcast(&state->drained);
  }
  pthread_mutex_unlock(&state->mutex);
}

void hook_call_gate_close_and_drain(HookCallGateState* state) {
  if (state == nullptr) return;
  pthread_mutex_lock(&state->mutex);
  state->accepting = false;
  while (state->active_calls != 0) {
    pthread_cond_wait(&state->drained, &state->mutex);
  }
  pthread_mutex_unlock(&state->mutex);
}

bool hook_call_gate_accepting(HookCallGateState* state) {
  if (state == nullptr) return false;
  pthread_mutex_lock(&state->mutex);
  const bool accepting = state->accepting;
  pthread_mutex_unlock(&state->mutex);
  return accepting;
}

std::size_t hook_call_gate_active_calls(HookCallGateState* state) {
  if (state == nullptr) return 0;
  pthread_mutex_lock(&state->mutex);
  const std::size_t active = state->active_calls;
  pthread_mutex_unlock(&state->mutex);
  return active;
}

HookCallLease::HookCallLease(HookCallGateState* state)
    : state_(state), acquired_(hook_call_gate_enter(state)) {}

HookCallLease::~HookCallLease() {
  if (acquired_) hook_call_gate_leave(state_);
}

}  // namespace entryevo
