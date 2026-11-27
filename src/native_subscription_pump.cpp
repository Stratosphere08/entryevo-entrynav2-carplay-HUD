// Native subscribe retry architecture reference:
// Required Notice: Copyright (c) 2026 nivanikov - EntryNav2 CarPlay Cluster
// Lease ownership and generation checks are new host-side safety contracts.

#include "native_subscription_pump.h"

#include <limits>
#include <utility>

namespace entryevo {
namespace {

std::uint64_t delayed(std::uint64_t now, std::uint64_t delay) {
  const std::uint64_t maximum = std::numeric_limits<std::uint64_t>::max();
  return delay > maximum - now ? maximum : now + delay;
}

NativeSubscriptionOutcome waiting(NativeSubscriptionEvent event,
                                  const SessionToken& token = SessionToken()) {
  NativeSubscriptionOutcome outcome;
  outcome.event = event;
  outcome.token = token;
  return outcome;
}

}  // namespace

NativeSubscriptionPump::NativeSubscriptionPump(
    AcquireNativeStartCallLease acquire, std::uint16_t component_id,
    std::uint64_t retry_delay_ms)
    : acquire_(std::move(acquire)),
      component_id_(component_id),
      retry_delay_ms_(retry_delay_ms) {}

bool NativeSubscriptionPump::valid() const {
  return static_cast<bool>(acquire_) && component_id_ != 0 && retry_delay_ms_ != 0;
}

NativeSubscriptionOutcome NativeSubscriptionPump::tick(std::uint64_t now_ms) {
  if (!valid()) {
    return waiting(NativeSubscriptionEvent::kRejected);
  }
  if (now_ms < next_attempt_ms_) {
    return waiting(NativeSubscriptionEvent::kBackoff);
  }

  std::unique_ptr<NativeStartCallLease> lease = acquire_();
  if (!lease) {
    next_attempt_ms_ = delayed(now_ms, retry_delay_ms_);
    return waiting(NativeSubscriptionEvent::kWaiting);
  }
  const SessionToken token = lease->session();
  if (!token.valid() || !lease->can_subscribe()) {
    return waiting(NativeSubscriptionEvent::kWaiting, token);
  }

  NativeSubscriptionOutcome outcome;
  outcome.token = token;
  outcome.native_called = true;
  outcome.native_result = lease->start_route_guidance(component_id_);
  next_attempt_ms_ = delayed(now_ms, retry_delay_ms_);
  outcome.event = lease->mark_subscribed()
      ? NativeSubscriptionEvent::kCallReturned
      : NativeSubscriptionEvent::kSessionChanged;
  return outcome;
}

}  // namespace entryevo
