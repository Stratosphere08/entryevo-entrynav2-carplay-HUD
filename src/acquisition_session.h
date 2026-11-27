#ifndef ENTRYEVO_ACQUISITION_SESSION_H
#define ENTRYEVO_ACQUISITION_SESSION_H

#include <cstdint>

namespace entryevo {

using SessionGeneration = std::uint64_t;

struct SessionToken {
  SessionToken() = default;
  explicit SessionToken(SessionGeneration value) : generation(value) {}

  SessionGeneration generation = 0;

  bool valid() const { return generation != 0; }
};

inline bool operator==(const SessionToken& a, const SessionToken& b) {
  return a.generation == b.generation;
}

inline bool operator!=(const SessionToken& a, const SessionToken& b) {
  return !(a == b);
}

// Session policy for the EntryNav2 acquisition adapter. A new Identify creates
// a new generation and resets every flag. No Cinemo/IAP pointer is stored here:
// native object ownership must be supplied by the eventual process integration.
// All methods are fail-closed for absent, stale or ended generations.
class AcquisitionSession {
 public:
  SessionToken begin_identify();
  // Native session registries use a registry-wide generation to prevent two
  // successive native objects from independently reusing the same token.
  SessionToken begin_identify(SessionGeneration generation);
  void end(const SessionToken& token);

  bool mark_declaration_patched(const SessionToken& token);
  bool mark_identify_accepted(const SessionToken& token);
  bool mark_authentication_succeeded(const SessionToken& token);
  bool mark_subscribed(const SessionToken& token);

  bool can_subscribe(const SessionToken& token) const;
  bool accepts_data(const SessionToken& token) const;
  bool is_current(const SessionToken& token) const;
  SessionToken current() const;

 private:
  bool current_and_active(const SessionToken& token) const;

  SessionGeneration generation_ = 0;
  bool active_ = false;
  bool declaration_patched_ = false;
  bool identify_accepted_ = false;
  bool authentication_succeeded_ = false;
  bool subscribed_ = false;
};

}  // namespace entryevo

#endif
