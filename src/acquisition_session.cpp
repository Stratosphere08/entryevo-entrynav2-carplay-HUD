#include "acquisition_session.h"

namespace entryevo {

SessionToken AcquisitionSession::begin_identify() {
  SessionGeneration next = generation_ + 1;
  if (next == 0) {
    next = 1;
  }
  return begin_identify(next);
}

SessionToken AcquisitionSession::begin_identify(SessionGeneration generation) {
  if (generation == 0) {
    return SessionToken();
  }
  generation_ = generation;
  active_ = true;
  declaration_patched_ = false;
  identify_accepted_ = false;
  authentication_succeeded_ = false;
  subscribed_ = false;
  return SessionToken{generation_};
}

void AcquisitionSession::end(const SessionToken& token) {
  if (!current_and_active(token)) {
    return;
  }
  active_ = false;
  declaration_patched_ = false;
  identify_accepted_ = false;
  authentication_succeeded_ = false;
  subscribed_ = false;
}

bool AcquisitionSession::mark_declaration_patched(const SessionToken& token) {
  if (!current_and_active(token)) {
    return false;
  }
  declaration_patched_ = true;
  return true;
}

bool AcquisitionSession::mark_identify_accepted(const SessionToken& token) {
  if (!current_and_active(token)) {
    return false;
  }
  identify_accepted_ = true;
  return true;
}

bool AcquisitionSession::mark_authentication_succeeded(const SessionToken& token) {
  if (!current_and_active(token)) {
    return false;
  }
  authentication_succeeded_ = true;
  return true;
}

bool AcquisitionSession::can_subscribe(const SessionToken& token) const {
  return current_and_active(token) && declaration_patched_ && identify_accepted_ &&
         authentication_succeeded_ && !subscribed_;
}

bool AcquisitionSession::mark_subscribed(const SessionToken& token) {
  if (!can_subscribe(token)) {
    return false;
  }
  subscribed_ = true;
  return true;
}

bool AcquisitionSession::accepts_data(const SessionToken& token) const {
  return current_and_active(token) && declaration_patched_ && identify_accepted_ &&
         authentication_succeeded_;
}

bool AcquisitionSession::is_current(const SessionToken& token) const {
  return token.valid() && token.generation == generation_;
}

SessionToken AcquisitionSession::current() const {
  return SessionToken{active_ ? generation_ : 0};
}

bool AcquisitionSession::current_and_active(const SessionToken& token) const {
  return active_ && is_current(token);
}

}  // namespace entryevo
