#ifndef ENTRYEVO_NATIVE_SESSION_MANAGER_H
#define ENTRYEVO_NATIVE_SESSION_MANAGER_H

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>

#include "acquisition_session.h"
#include "native_subscription_pump.h"

namespace entryevo {

// The real CinemoCreateIAP ABI returns an integer CinemoError-style status.
// Zero means success; all other values are returned unchanged by create_iap().
using NativeCreateIapCall = std::function<int(void** out)>;
using NativeStartRouteGuidanceCall =
    std::function<int(void* native_iap, std::uint16_t component_id)>;
// A nonblocking probe of the current object's guidance channel. The channel may
// become ready after Create; it is checked by can_subscribe() and rechecked
// immediately before Start while the caller holds a lifetime lease.
using NativeChannelLiveCall = std::function<bool(void* native_iap)>;

// This callback is an ownership-hook boundary, not a guessed Cinemo destructor.
// A real integration may release the native object only through this callback.
// It is invoked after the last lease for that generation has gone away.
using NativeReleaseIapCall = std::function<void(void* native_iap)>;

struct NativeSessionManagerSnapshot {
  SessionToken current;
  bool accepting = false;
  bool torn_down = false;
  std::size_t records = 0;
  std::size_t active_leases = 0;
  std::size_t native_calls = 0;
  std::size_t released_objects = 0;
};

// Thread-safe native session registry. A lease pins the native ownership record,
// never a detached raw pointer. Replacing or ending a session rejects new leases
// immediately and defers release until old calls have returned. teardown() is
// idempotent, prevents new work and waits for every outstanding lease.
class NativeSessionManager {
 public:
  NativeSessionManager(NativeStartRouteGuidanceCall start,
                       NativeReleaseIapCall release = NativeReleaseIapCall(),
                       NativeChannelLiveCall channel_live = NativeChannelLiveCall());
  ~NativeSessionManager();

  NativeSessionManager(const NativeSessionManager&) = delete;
  NativeSessionManager& operator=(const NativeSessionManager&) = delete;

  // Matches the int-returning native Create ABI. Invalid arguments return the
  // statically recovered CINEMO_ERROR_INVALID_ARGUMENT value (11). A session is
  // registered only when status == 0, out != null and *out != null. Failures and
  // success-with-null never displace the current session.
  int create_iap(void** out, const NativeCreateIapCall& native_create);

  // A new outgoing Identify invalidates earlier leases but keeps the same native
  // object. This is separate from create_iap(), which replaces the object.
  SessionToken begin_identify();

  std::unique_ptr<NativeStartCallLease> acquire_start_lease();

  bool mark_declaration_patched(const SessionToken& token);
  bool mark_identify_accepted(const SessionToken& token);
  bool mark_authentication_succeeded(const SessionToken& token);
  bool accepts_data(const SessionToken& token) const;

  // Ends only the matching current generation and eventually releases its
  // native ownership record. Old tokens cannot end a newer session.
  bool end(const SessionToken& token);

  void teardown();
  NativeSessionManagerSnapshot snapshot() const;

 private:
  class Impl;
  std::shared_ptr<Impl> impl_;
};

}  // namespace entryevo

#endif
