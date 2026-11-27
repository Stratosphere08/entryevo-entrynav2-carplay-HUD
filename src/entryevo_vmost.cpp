// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// EntryEvo libvmostclient ABI reference; bounded inbox and lifecycle are new.

#include "entryevo_vmost.h"

#include <dlfcn.h>
#include <poll.h>
#include <sys/stat.h>

#include <cerrno>
#include <cstring>
#include <utility>

namespace entryevo {
namespace {

bool socket_exists(const std::string& path) {
  struct stat status;
  return !path.empty() && stat(path.c_str(), &status) == 0 &&
         S_ISSOCK(status.st_mode);
}

template <typename Function>
bool resolve(void* library, const char* name, Function* function) {
  void* const address = dlsym(library, name);
  static_assert(sizeof(address) == sizeof(*function),
                "POSIX function pointer representation");
  std::memcpy(function, &address, sizeof(address));
  return address != nullptr;
}

}  // namespace

struct EntryEvoVmostTransport::OutMessage {
  std::uint16_t address;
  std::uint8_t fblock;
  std::uint8_t instance;
  std::uint16_t function;
  std::uint16_t reserved;
  std::uint32_t operation;
  std::uint16_t length;
  std::uint16_t reserved2;
  const std::uint8_t* data;
  std::uint32_t channel;
};

bool parse_vmost_message(const void* raw, VmostMessage* message) {
  if (raw == nullptr || message == nullptr) return false;
  const std::uint8_t* const bytes = static_cast<const std::uint8_t*>(raw);
  std::uint16_t address = 0;
  std::uint16_t function = 0;
  std::uint32_t operation = 0;
  std::uint16_t length = 0;
  const std::uint8_t* data = nullptr;
  std::memcpy(&address, bytes, sizeof(address));
  std::memcpy(&function, bytes + 4, sizeof(function));
  std::memcpy(&operation, bytes + 8, sizeof(operation));
  std::memcpy(&length, bytes + 12, sizeof(length));
  std::memcpy(&data, bytes + 16, sizeof(data));
  if (length > 4096 || operation > 0xf || (length != 0 && data == nullptr)) {
    return false;
  }
  VmostMessage parsed;
  parsed.address = address;
  parsed.fblock = bytes[2];
  parsed.instance = bytes[3];
  parsed.function = function;
  parsed.operation = operation;
  if (length != 0) parsed.data.assign(data, data + length);
  *message = parsed;
  return true;
}

EntryEvoVmostTransport::EntryEvoVmostTransport()
    : socket_path_("/var/run/vmost_sockstream"),
      library_path_("libvmostclient.so.1") {}

EntryEvoVmostTransport::EntryEvoVmostTransport(
    const std::string& socket_path, const std::string& library_path)
    : socket_path_(socket_path), library_path_(library_path) {}

EntryEvoVmostTransport::~EntryEvoVmostTransport() { close(); }

bool EntryEvoVmostTransport::resolve_symbols() {
  bool complete = resolve(library_, "vmostConnect", &connect_);
  complete &= resolve(library_, "vmostFblockShadowRegister", &shadow_register_);
  complete &= resolve(library_, "vmostFblockShadowDeregister",
                      &shadow_deregister_);
  complete &= resolve(library_, "vmostFileDescriptorGet", &descriptor_get_);
  complete &= resolve(library_, "vmostProcessMessages", &process_messages_);
  complete &= resolve(library_, "vmostDisconnect", &disconnect_);
  complete &= resolve(library_, "vmostMostMsgSend", &send_);
  (void)resolve(library_, "vmostMostPacketizerFlush", &packetizer_flush_);
  return complete;
}

bool EntryEvoVmostTransport::open() {
  if (connected_) return true;
  if (!socket_exists(socket_path_)) {
    error_ = "vmostd socket is absent";
    return false;
  }
  if (library_ == nullptr) {
    library_ = dlopen(library_path_.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (library_ == nullptr) {
      const char* const reason = dlerror();
      error_ = reason != nullptr ? reason : "libvmostclient load failed";
      return false;
    }
  }
  if (!resolve_symbols()) {
    error_ = "libvmostclient symbols are incomplete";
    close();
    return false;
  }
  errno = 0;
  const int connect_result = connect_(received, this, 0);
  if (connect_result != 0) {
    error_ = "vmostConnect rc=" + std::to_string(connect_result) +
             " errno=" + std::to_string(errno);
    close();
    return false;
  }
  fd_ = -1;
  errno = 0;
  const int descriptor_result = descriptor_get_(&fd_);
  if (descriptor_result != 0 || fd_ < 0) {
    error_ = "vmostFileDescriptorGet rc=" + std::to_string(descriptor_result) +
             " fd=" + std::to_string(fd_) + " errno=" + std::to_string(errno);
    close();
    return false;
  }
  connected_ = true;
  error_.clear();
  return true;
}

int EntryEvoVmostTransport::send(const VmostMessage& message) {
#if INTPTR_MAX == INT32_MAX
  static_assert(sizeof(OutMessage) == 24,
                "recovered ARM32 vmost message layout");
#endif
  if (!connected_ || message.operation > 0xf || message.data.size() > 4096) {
    return -1;
  }
  OutMessage out = {};
  out.address = message.address;
  out.fblock = message.fblock;
  out.instance = message.instance;
  out.function = message.function;
  out.operation = message.operation;
  out.length = static_cast<std::uint16_t>(message.data.size());
  out.data = message.data.empty() ? nullptr : message.data.data();
  out.channel = message.channel;
  return send_(&out);
}

int EntryEvoVmostTransport::flush_packetizer(std::uint16_t address,
                                             std::uint8_t fblock,
                                             std::uint8_t instance,
                                             std::uint16_t function,
                                             std::uint32_t operation) {
  if (!connected_ || packetizer_flush_ == nullptr) return -1;
  return packetizer_flush_(address, fblock, instance, function, operation);
}

int EntryEvoVmostTransport::shadow(std::uint8_t fblock,
                                   std::uint8_t instance, bool on) {
  if (!connected_) return -1;
  return on ? shadow_register_(fblock, instance)
            : shadow_deregister_(fblock, instance);
}

int EntryEvoVmostTransport::pump(int timeout_ms) {
  if (!connected_ || fd_ < 0) {
    error_ = "pump called without a connected descriptor";
    return -1;
  }
  pollfd descriptor;
  descriptor.fd = fd_;
  descriptor.events = POLLIN;
  descriptor.revents = 0;
  const int ready = poll(&descriptor, 1, timeout_ms);
  if (ready < 0) {
    // The upstream EntryNav2 reader retries EINTR. A signal interruption does
    // not prove that vmostd disconnected and must not permanently disable HUD.
    if (errno == EINTR) return 0;
    error_ = "poll errno=" + std::to_string(errno);
    return -1;
  }
  if (ready == 0) return 0;
  if ((descriptor.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0) {
    error_ = "poll revents=" + std::to_string(descriptor.revents);
    return -1;
  }
  if ((descriptor.revents & POLLIN) == 0) return 0;
  const int processed = process_messages_();
  if (processed != 0) {
    error_ = "vmostProcessMessages rc=" + std::to_string(processed) +
             " errno=" + std::to_string(errno);
  }
  return processed;
}

void EntryEvoVmostTransport::received(void* raw, void* user) {
  EntryEvoVmostTransport* const self =
      static_cast<EntryEvoVmostTransport*>(user);
  if (self == nullptr) return;
  VmostMessage message;
  if (!parse_vmost_message(raw, &message)) return;
  std::lock_guard<std::mutex> lock(self->mutex_);
  if (self->inbox_.size() >= 128) self->inbox_.pop_front();
  self->inbox_.push_back(std::move(message));
}

bool EntryEvoVmostTransport::next(VmostMessage* message) {
  if (message == nullptr) return false;
  std::lock_guard<std::mutex> lock(mutex_);
  if (inbox_.empty()) return false;
  *message = std::move(inbox_.front());
  inbox_.pop_front();
  return true;
}

void EntryEvoVmostTransport::close() {
  if (connected_ && disconnect_ != nullptr) (void)disconnect_();
  connected_ = false;
  fd_ = -1;
  // Match the reference long-lived reader: vmostclient and its GLib/DLT
  // dependencies retain thread-local destructors. Keep them mapped until
  // process exit; close() may be followed by open() on this same transport.
  std::lock_guard<std::mutex> lock(mutex_);
  inbox_.clear();
}

}  // namespace entryevo
