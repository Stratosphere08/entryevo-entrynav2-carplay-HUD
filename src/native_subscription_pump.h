#ifndef ENTRYEVO_NATIVE_SUBSCRIPTION_PUMP_H
#define ENTRYEVO_NATIVE_SUBSCRIPTION_PUMP_H

#include <cstdint>
#include <functional>
#include <memory>

#include "acquisition_session.h"

namespace entryevo {

// A lease keeps one current native IAP/session object alive for the complete
// StartRouteGuidanceUpdates call. Implementations must not hand out a cached
// raw IAP pointer without this lifetime guarantee. The integer native result is
// preserved but not interpreted as proof that iPhone guidance is active.
class NativeStartCallLease {
 public:
  virtual ~NativeStartCallLease() = default;
  virtual SessionToken session() const = 0;
  virtual bool can_subscribe() const = 0;
  virtual int start_route_guidance(std::uint16_t component_id) = 0;
  virtual bool mark_subscribed() = 0;
};

using AcquireNativeStartCallLease =
    std::function<std::unique_ptr<NativeStartCallLease>()>;

enum class NativeSubscriptionEvent {
  kWaiting,
  kBackoff,
  kCallReturned,
  kSessionChanged,
  kRejected,
};

struct NativeSubscriptionOutcome {
  NativeSubscriptionEvent event = NativeSubscriptionEvent::kRejected;
  SessionToken token;
  bool native_called = false;
  int native_result = 0;
};

// Deterministic subscription policy used by a JoinableNativeWorker tick. A new
// lease is acquired for every attempt. Backoff applies only when no lease is
// available or a call crossed a session change; a returned call is marked once
// through the same generation-checked lease.
class NativeSubscriptionPump {
 public:
  NativeSubscriptionPump(AcquireNativeStartCallLease acquire,
                         std::uint16_t component_id,
                         std::uint64_t retry_delay_ms);

  bool valid() const;
  NativeSubscriptionOutcome tick(std::uint64_t now_ms);

 private:
  AcquireNativeStartCallLease acquire_;
  std::uint16_t component_id_;
  std::uint64_t retry_delay_ms_;
  std::uint64_t next_attempt_ms_ = 0;
};

}  // namespace entryevo

#endif
