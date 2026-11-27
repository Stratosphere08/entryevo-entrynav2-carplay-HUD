// Required Notice: Copyright (c) 2026 nivanikov - EntryNav2 CarPlay Cluster
// Linux EntryEvo integration; no transport Recv hook or link-layer injection.

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "carplay_hook_bridge.h"
#include "entryevo_guidance_udp.h"
#include "hook_call_gate.h"

#include <dlfcn.h>
#include <fcntl.h>
#include <pthread.h>
#include <unistd.h>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

namespace {

using Encode = int (*)(void*, void*);
using Decode = int (*)(void*, const std::uint8_t*, int);
using CreateIap = int (*)(void**);

Encode real_encode = nullptr;
Decode real_decode = nullptr;
CreateIap real_create = nullptr;
pthread_once_t resolve_once = PTHREAD_ONCE_INIT;
entryevo::HookCallGateState hook_calls = ENTRYEVO_HOOK_CALL_GATE_INITIALIZER;
pthread_mutex_t runtime_lock = PTHREAD_MUTEX_INITIALIZER;
entryevo::F54FrameSink* runtime_sink = nullptr;
entryevo::CarPlayHookBridge* runtime_bridge = nullptr;
int carplay_process = -1;

void log_line(const char* line) {
  const int fd = open("/tmp/entryevo-guidance.log",
                      O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
  if (fd < 0) return;
  char bounded[512];
  const int count = snprintf(bounded, sizeof(bounded), "%s\n", line);
  if (count > 0) {
    const std::size_t size = static_cast<std::size_t>(count) < sizeof(bounded)
                                 ? static_cast<std::size_t>(count)
                                 : sizeof(bounded) - 1;
    (void)write(fd, bounded, size);
  }
  close(fd);
}

template <typename Function>
void assign_symbol(void* address, Function* function) {
  static_assert(sizeof(address) == sizeof(*function),
                "POSIX function pointer representation");
  std::memcpy(function, &address, sizeof(address));
}

void resolve_originals() {
  assign_symbol(dlsym(RTLD_NEXT,
                      "_ZNK14NmeIAP2Message6EncodeER8NmeArrayIhE"),
                &real_encode);
  assign_symbol(dlsym(RTLD_NEXT,
                      "_ZN14NmeIAP2Message6DecodeEPKhi"),
                &real_decode);
  assign_symbol(dlsym(RTLD_NEXT, "CinemoCreateIAP"), &real_create);
  if (real_encode == nullptr) {
    log_line("original Encode symbol unavailable; forwarding disabled");
  }
  if (real_decode == nullptr) {
    log_line("original Decode symbol unavailable; forwarding disabled");
  }
  if (real_create == nullptr) {
    log_line("original CinemoCreateIAP symbol unavailable; creation rejected");
  }
}

bool is_carplay() {
  if (carplay_process >= 0) return carplay_process == 1;
  carplay_process = 0;
  const int fd = open("/proc/self/comm", O_RDONLY | O_CLOEXEC);
  char name[32] = {};
  if (fd >= 0) {
    const ssize_t count = read(fd, name, sizeof(name) - 1);
    close(fd);
    if (count > 0) {
      carplay_process = std::strncmp(name, "CARPLAY", 7) == 0 ? 1 : 0;
    }
  }
  return carplay_process == 1;
}

entryevo::GuidanceCandidateMode configured_mode() {
  const char* const value = std::getenv("ENTRYEVO_GUIDANCE_MODE");
  if (value == nullptr) return entryevo::GuidanceCandidateMode::kObserveOnly;
  if (std::strcmp(value, "declare") == 0) {
    return entryevo::GuidanceCandidateMode::kDeclareOnly;
  }
  if (std::strcmp(value, "receive") == 0) {
    return entryevo::GuidanceCandidateMode::kReceiveOnly;
  }
  if (std::strcmp(value, "hud") == 0) {
    return entryevo::GuidanceCandidateMode::kHudOutput;
  }
  return entryevo::GuidanceCandidateMode::kObserveOnly;
}

std::uint16_t configured_component() {
  const char* const value = std::getenv("ENTRYEVO_RGD_COMPONENT");
  if (value == nullptr || *value == '\0') return 0x0f0e;
  char* end = nullptr;
  const unsigned long parsed = std::strtoul(value, &end, 0);
  return end != value && end != nullptr && *end == '\0' && parsed > 0 &&
                 parsed <= 65535UL
             ? static_cast<std::uint16_t>(parsed)
             : 0x0f0e;
}

void* native_allocate(void*, std::size_t size) { return std::malloc(size); }
void native_deallocate(void*, void* p) { std::free(p); }

std::uint64_t monotonic_ms() {
  return static_cast<std::uint64_t>(
      std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::steady_clock::now().time_since_epoch()).count());
}

bool creation_channel_live(void* iap);

void runtime_shutdown() {
  // Close Hook admission and drain candidate work before stopping the native
  // worker and loopback endpoint. MOST belongs to the independent forwarder.
  entryevo::hook_call_gate_close_and_drain(&hook_calls);
  pthread_mutex_lock(&runtime_lock);
  if (runtime_bridge != nullptr) runtime_bridge->stop();
  if (runtime_sink != nullptr) {
    static_cast<entryevo::EntryEvoGuidanceUdpSink*>(runtime_sink)->stop();
  }
  pthread_mutex_unlock(&runtime_lock);
  log_line("runtime shutdown complete; Hook calls drained");
}

entryevo::CarPlayHookBridge* bridge() {
  pthread_mutex_lock(&runtime_lock);
  if (runtime_bridge == nullptr) {
    try {
      entryevo::EntryEvoGuidanceUdpSink* const udp =
          new entryevo::EntryEvoGuidanceUdpSink();
      runtime_sink = udp;
      entryevo::NmeArrayAllocator allocator;
      allocator.allocate = native_allocate;
      allocator.deallocate = native_deallocate;
      runtime_bridge = new entryevo::CarPlayHookBridge(
          *runtime_sink, allocator, configured_component(), configured_mode(),
          entryevo::CarPlayPointerCodec(), creation_channel_live);
      runtime_bridge->set_layout(udp->layout());
    } catch (...) {
      delete runtime_bridge;
      runtime_bridge = nullptr;
      delete runtime_sink;
      runtime_sink = nullptr;
    }
    if (runtime_bridge == nullptr) {
      log_line("runtime unavailable; stock CarPlay passthrough");
    } else {
      (void)std::atexit(runtime_shutdown);
      log_line("runtime ready; configured staged mode");
    }
  }
  entryevo::CarPlayHookBridge* const result = runtime_bridge;
  pthread_mutex_unlock(&runtime_lock);
  return result;
}

bool concrete_real_iap(void* iap) {
  if (iap == nullptr) return false;
  void* const* const vtable = *static_cast<void***>(iap);
  if (vtable == nullptr || vtable[67] == nullptr) return false;
  Dl_info info;
  if (dladdr(vtable[67], &info) == 0 || info.dli_fbase == nullptr ||
      info.dli_fname == nullptr ||
      std::strstr(info.dli_fname, "libNmeSDK") == nullptr) {
    return false;
  }
  const uintptr_t offset = reinterpret_cast<uintptr_t>(vtable[67]) -
                           reinterpret_cast<uintptr_t>(info.dli_fbase);
  return offset == 0x1897c0U &&
         entryevo::carplay_iap_has_concrete_start(iap, vtable[67]);
}

bool creation_channel_live(void* iap) {
  if (iap == nullptr) return false;
  void* channel = nullptr;
  std::memcpy(&channel, static_cast<std::uint8_t*>(iap) + 0x80,
              sizeof(channel));
  return channel != nullptr;
}

}  // namespace

extern "C" {

int entryevo_encode(void* self, void* array)
    __asm__("_ZNK14NmeIAP2Message6EncodeER8NmeArrayIhE");
int entryevo_encode(void* self, void* array) {
  pthread_once(&resolve_once, resolve_originals);
  if (real_encode == nullptr) return -1;
  const int result = real_encode(self, array);
  if (!is_carplay()) return result;
  try {
    entryevo::HookCallLease active(&hook_calls);
    if (!active.acquired()) return result;
    entryevo::CarPlayHookBridge* const current = bridge();
    if (current != nullptr) {
      const entryevo::CandidateIdentifyResult observed =
          current->outgoing_identify(array);
      // Encode also handles unrelated iAP2 messages. Keep those out of the
      // Identify log, but retain a session flag for genuine Identify failures.
      if (observed.replacement.error != "not a valid outgoing Identify body") {
        char line[192];
        (void)snprintf(line, sizeof(line),
                       "identify status=%d ready=%d session=%d old=%zu new=%zu",
                       static_cast<int>(observed.replacement.status),
                       observed.declaration_ready ? 1 : 0,
                       observed.native_session.valid() ? 1 : 0,
                       observed.replacement.old_size,
                       observed.replacement.new_size);
        log_line(line);
      }
    }
  } catch (...) {
    log_line("Encode integration rejected; stock result preserved");
  }
  return result;
}

int entryevo_decode(void* self, const std::uint8_t* data, int size)
    __asm__("_ZN14NmeIAP2Message6DecodeEPKhi");
int entryevo_decode(void* self, const std::uint8_t* data, int size) {
  pthread_once(&resolve_once, resolve_originals);
  if (is_carplay() && data != nullptr && size > 0) {
    try {
      entryevo::HookCallLease active(&hook_calls);
      if (!active.acquired()) {
        return real_decode != nullptr ? real_decode(self, data, size) : -1;
      }
      entryevo::CarPlayHookBridge* const current = bridge();
      if (current != nullptr) {
        entryevo::EntryEvoGuidanceUdpSink* const sink =
            static_cast<entryevo::EntryEvoGuidanceUdpSink*>(runtime_sink);
        const entryevo::CandidateDecodeResult observed =
            current->incoming_message(data, static_cast<std::size_t>(size),
                                      monotonic_ms());
        if (observed.recognized) {
          char line[512];
          (void)snprintf(
              line, sizeof(line),
              "decode id=%04x status=%d type=%u distance_m=%u "
              "distance_text=%.16s unit=%u road_bytes=%zu output=%d udp=%d",
              static_cast<unsigned>(observed.message_id),
              static_cast<int>(observed.guidance.status),
              static_cast<unsigned>(observed.maneuver_type),
              static_cast<unsigned>(observed.distance_m),
              observed.distance_text.c_str(),
              static_cast<unsigned>(observed.display_distance_unit),
              observed.road_bytes, observed.output_accepted ? 1 : 0,
              sink->layout().output_enabled ? 1 : 0);
          log_line(line);
        }
      }
    } catch (...) {
      log_line("Decode integration rejected; stock decode continues");
    }
  }
  return real_decode != nullptr ? real_decode(self, data, size) : -1;
}

int CinemoCreateIAP(void** out) {
  pthread_once(&resolve_once, resolve_originals);
  if (real_create == nullptr) return 11;
  const int result = real_create(out);
  if (!is_carplay()) return result;
  try {
    entryevo::HookCallLease active(&hook_calls);
    if (!active.acquired()) return result;
    // Never inspect a failed Create output: it need not contain a valid object.
    const bool object = result == 0 && out != nullptr && *out != nullptr;
    const bool concrete = object && concrete_real_iap(*out);
    const bool channel = object && creation_channel_live(*out);
    const bool adoptable = object && concrete;
    entryevo::CarPlayHookBridge* const current = bridge();
    int adopt_status = -1;
    if (current != nullptr && object) {
      adopt_status = current->adopt_created_iap(out, result, concrete);
    }
    char line[192];
    (void)snprintf(line, sizeof(line),
                   "create status=%d object=%d concrete=%d channel=%d "
                   "adoptable=%d adopt=%d",
                   result, object ? 1 : 0, concrete ? 1 : 0,
                   channel ? 1 : 0, adoptable ? 1 : 0, adopt_status);
    log_line(line);
  } catch (...) {
    log_line("Create integration rejected; stock IAP preserved");
  }
  return result;
}

}  // extern "C"
