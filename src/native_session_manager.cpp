// Native subscribe architecture reference:
// Required Notice: Copyright (c) 2026 nivanikov - EntryNav2 CarPlay Cluster
// Status-safe creation, lease pinning and deferred release are new contracts.

#include "native_session_manager.h"

#include <algorithm>
#include <condition_variable>
#include <mutex>
#include <utility>
#include <vector>

namespace entryevo {
namespace {

const int kCinemoInvalidArgument = 11;

struct NativeRecord {
  explicit NativeRecord(void* value) : native_iap(value) {}

  void* const native_iap;
  AcquisitionSession policy;
  std::size_t leases = 0;
  bool current = true;
  bool released = false;
};

}  // namespace

class NativeSessionManager::Impl
    : public std::enable_shared_from_this<NativeSessionManager::Impl> {
 public:
  Impl(NativeStartRouteGuidanceCall start, NativeReleaseIapCall release,
       NativeChannelLiveCall channel_live)
      : start_(std::move(start)),
        release_(std::move(release)),
        channel_live_(std::move(channel_live)) {}

  ~Impl() { teardown(); }

  int create_iap(void** out, const NativeCreateIapCall& native_create) {
    if (out == nullptr || !native_create || !start_) {
      return kCinemoInvalidArgument;
    }
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (torn_down_) {
        return kCinemoInvalidArgument;
      }
    }

    // Do not hold the registry lock across unknown native code. Registration is
    // based on both the exact returned status and the output pointer.
    const int status = native_create(out);
    if (status != 0 || *out == nullptr) {
      return status;
    }

    std::vector<void*> releases;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (torn_down_) {
        // The native create succeeded concurrently with teardown. Own and
        // release this new object instead of registering unusable state.
        if (release_) {
          releases.push_back(*out);
        }
      } else {
        retire_current_locked(&releases);
        std::shared_ptr<NativeRecord> record(new NativeRecord(*out));
        record->policy.begin_identify(next_generation_locked());
        records_.push_back(record);
        current_ = record;
      }
    }
    run_releases(releases);
    return status;
  }

  SessionToken begin_identify() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (torn_down_ || !current_ || !current_->current) {
      return SessionToken();
    }
    return current_->policy.begin_identify(next_generation_locked());
  }

  std::unique_ptr<NativeStartCallLease> acquire_start_lease();

  bool mark_declaration_patched(const SessionToken& token) {
    return mutate_current(token, &AcquisitionSession::mark_declaration_patched);
  }

  bool mark_identify_accepted(const SessionToken& token) {
    return mutate_current(token, &AcquisitionSession::mark_identify_accepted);
  }

  bool mark_authentication_succeeded(const SessionToken& token) {
    return mutate_current(token, &AcquisitionSession::mark_authentication_succeeded);
  }

  bool accepts_data(const SessionToken& token) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return current_unlocked(token) && current_->policy.accepts_data(token);
  }

  bool end(const SessionToken& token) {
    std::vector<void*> releases;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (!current_unlocked(token)) {
        return false;
      }
      current_->policy.end(token);
      retire_current_locked(&releases);
    }
    run_releases(releases);
    return true;
  }

  void teardown() {
    std::vector<void*> releases;
    {
      std::unique_lock<std::mutex> lock(mutex_);
      if (!torn_down_) {
        torn_down_ = true;
        retire_current_locked(&releases);
      }
      empty_.wait(lock, [this] { return active_leases_ == 0; });
      for (const std::shared_ptr<NativeRecord>& record : records_) {
        collect_release_locked(record, &releases);
      }
    }
    run_releases(releases);

    // A second/concurrent teardown may already have run the callbacks. Clear
    // records only after every lease is gone and callbacks above are complete.
    std::lock_guard<std::mutex> lock(mutex_);
    if (active_leases_ == 0) {
      current_.reset();
      records_.clear();
    }
  }

  NativeSessionManagerSnapshot snapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    NativeSessionManagerSnapshot result;
    result.current = current_ && current_->current ? current_->policy.current()
                                                   : SessionToken();
    result.accepting = !torn_down_;
    result.torn_down = torn_down_;
    result.records = records_.size();
    result.active_leases = active_leases_;
    result.native_calls = native_calls_;
    result.released_objects = released_objects_;
    return result;
  }

 private:
  class Lease;

  SessionGeneration next_generation_locked() {
    ++generation_;
    if (generation_ == 0) {
      ++generation_;
    }
    return generation_;
  }

  bool current_unlocked(const SessionToken& token) const {
    return !torn_down_ && current_ && current_->current &&
           current_->policy.is_current(token) && token.valid();
  }

  bool mutate_current(const SessionToken& token,
                      bool (AcquisitionSession::*method)(const SessionToken&)) {
    std::lock_guard<std::mutex> lock(mutex_);
    return current_unlocked(token) && (current_->policy.*method)(token);
  }

  void retire_current_locked(std::vector<void*>* releases) {
    if (!current_) {
      return;
    }
    current_->current = false;
    current_->policy.end(current_->policy.current());
    if (current_->leases == 0) {
      collect_release_locked(current_, releases);
    }
    current_.reset();
  }

  void collect_release_locked(const std::shared_ptr<NativeRecord>& record,
                              std::vector<void*>* releases) {
    if (!record || record->released || record->current || record->leases != 0) {
      return;
    }
    record->released = true;
    if (release_ && record->native_iap != nullptr) {
      releases->push_back(record->native_iap);
    } else {
      ++released_objects_;
    }
  }

  void run_releases(const std::vector<void*>& releases) {
    for (void* native_iap : releases) {
      release_(native_iap);
      std::lock_guard<std::mutex> lock(mutex_);
      ++released_objects_;
    }
  }

  void release_lease(const std::shared_ptr<NativeRecord>& record) {
    std::vector<void*> releases;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (record->leases == 0 || active_leases_ == 0) {
        return;
      }
      --record->leases;
      --active_leases_;
      if (!record->current && record->leases == 0) {
        collect_release_locked(record, &releases);
      }
      if (active_leases_ == 0) {
        empty_.notify_all();
      }
    }
    run_releases(releases);
  }

  bool can_subscribe(const std::shared_ptr<NativeRecord>& record,
                     const SessionToken& token) const {
    std::lock_guard<std::mutex> lock(mutex_);
    // The lease pins this record. The production probe only reads iap+0x80 and
    // never calls back into Cinemo while the registry mutex is held.
    return current_unlocked(token) && current_ == record &&
           current_->policy.can_subscribe(token) &&
           (!channel_live_ || channel_live_(current_->native_iap));
  }

  int start(const std::shared_ptr<NativeRecord>& record,
            const SessionToken& token, std::uint16_t component_id) {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      // Recheck immediately before Start: readiness at an earlier pump tick is
      // not sufficient if the channel disappeared in the meantime.
      if (!current_unlocked(token) || current_ != record ||
          !current_->policy.can_subscribe(token) ||
          (channel_live_ && !channel_live_(current_->native_iap))) {
        return kCinemoInvalidArgument;
      }
      ++native_calls_;
    }
    // The record lease remains held until this function returns. The native
    // ownership hook may therefore not release the object concurrently.
    return start_(record->native_iap, component_id);
  }

  bool mark_subscribed(const std::shared_ptr<NativeRecord>& record,
                       const SessionToken& token) {
    std::lock_guard<std::mutex> lock(mutex_);
    return current_unlocked(token) && current_ == record &&
           current_->policy.mark_subscribed(token);
  }

  mutable std::mutex mutex_;
  std::condition_variable empty_;
  NativeStartRouteGuidanceCall start_;
  NativeReleaseIapCall release_;
  NativeChannelLiveCall channel_live_;
  std::shared_ptr<NativeRecord> current_;
  std::vector<std::shared_ptr<NativeRecord>> records_;
  SessionGeneration generation_ = 0;
  bool torn_down_ = false;
  std::size_t active_leases_ = 0;
  std::size_t native_calls_ = 0;
  std::size_t released_objects_ = 0;
};

class NativeSessionManager::Impl::Lease : public NativeStartCallLease {
 public:
  Lease(const std::shared_ptr<Impl>& impl,
        const std::shared_ptr<NativeRecord>& record)
      : impl_(impl), record_(record), token_(record->policy.current()) {}

  ~Lease() override {
    const std::shared_ptr<Impl> impl = impl_.lock();
    if (impl) {
      impl->release_lease(record_);
    }
  }

  SessionToken session() const override { return token_; }

  bool can_subscribe() const override {
    const std::shared_ptr<Impl> impl = impl_.lock();
    return impl && impl->can_subscribe(record_, token_);
  }

  int start_route_guidance(std::uint16_t component_id) override {
    const std::shared_ptr<Impl> impl = impl_.lock();
    return impl ? impl->start(record_, token_, component_id)
                : kCinemoInvalidArgument;
  }

  bool mark_subscribed() override {
    const std::shared_ptr<Impl> impl = impl_.lock();
    return impl && impl->mark_subscribed(record_, token_);
  }

 private:
  std::weak_ptr<Impl> impl_;
  std::shared_ptr<NativeRecord> record_;
  SessionToken token_;
};

std::unique_ptr<NativeStartCallLease>
NativeSessionManager::Impl::acquire_start_lease() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (torn_down_ || !current_ || !current_->current ||
      !current_->policy.current().valid()) {
    return std::unique_ptr<NativeStartCallLease>();
  }
  ++current_->leases;
  ++active_leases_;
  const std::shared_ptr<Impl> self = shared_from_this();
  return std::unique_ptr<NativeStartCallLease>(new Lease(self, current_));
}

NativeSessionManager::NativeSessionManager(NativeStartRouteGuidanceCall start,
                                           NativeReleaseIapCall release,
                                           NativeChannelLiveCall channel_live)
    : impl_(start ? new Impl(std::move(start), std::move(release),
                             std::move(channel_live))
                  : nullptr) {}

NativeSessionManager::~NativeSessionManager() {
  // Keep our shared Impl reference alive while teardown drains leases. Their
  // weak Impl pointers must still resolve when the final lease releases itself.
  if (impl_) {
    impl_->teardown();
  }
}

int NativeSessionManager::create_iap(void** out,
                                     const NativeCreateIapCall& native_create) {
  return impl_ ? impl_->create_iap(out, native_create) : kCinemoInvalidArgument;
}

SessionToken NativeSessionManager::begin_identify() {
  return impl_ ? impl_->begin_identify() : SessionToken();
}

std::unique_ptr<NativeStartCallLease>
NativeSessionManager::acquire_start_lease() {
  return impl_ ? impl_->acquire_start_lease()
               : std::unique_ptr<NativeStartCallLease>();
}

bool NativeSessionManager::mark_declaration_patched(const SessionToken& token) {
  return impl_ && impl_->mark_declaration_patched(token);
}

bool NativeSessionManager::mark_identify_accepted(const SessionToken& token) {
  return impl_ && impl_->mark_identify_accepted(token);
}

bool NativeSessionManager::mark_authentication_succeeded(const SessionToken& token) {
  return impl_ && impl_->mark_authentication_succeeded(token);
}

bool NativeSessionManager::accepts_data(const SessionToken& token) const {
  return impl_ && impl_->accepts_data(token);
}

bool NativeSessionManager::end(const SessionToken& token) {
  return impl_ && impl_->end(token);
}

void NativeSessionManager::teardown() {
  if (impl_) {
    impl_->teardown();
  }
}

NativeSessionManagerSnapshot NativeSessionManager::snapshot() const {
  return impl_ ? impl_->snapshot() : NativeSessionManagerSnapshot();
}

}  // namespace entryevo
