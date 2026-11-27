#ifndef ENTRYEVO_VMOST_H
#define ENTRYEVO_VMOST_H

#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

namespace entryevo {

const std::uint32_t kMostOpGet = 0x1;
const std::uint32_t kMostOpStartResultAck = 0x6;
const std::uint32_t kMostOpError = 0x9;
const std::uint32_t kMostOpStatus = 0xc;
const std::uint32_t kMostOpResultAck = 0xd;
const std::uint32_t kMostOpProcessing = 0xe;
const std::uint32_t kMostOpErrorAck = 0xf;

struct VmostMessage {
  std::uint16_t address = 0;
  std::uint8_t fblock = 0;
  std::uint8_t instance = 0;
  std::uint16_t function = 0;
  std::uint32_t operation = 0;
  std::vector<std::uint8_t> data;
  std::uint32_t channel = 0;
};

// Defensive codec for the recovered 24-byte ARM32 callback prefix.
bool parse_vmost_message(const void* raw, VmostMessage* message);

class VmostTransport {
 public:
  virtual ~VmostTransport() = default;
  virtual bool open() = 0;
  virtual int send(const VmostMessage& message) = 0;
  virtual int flush_packetizer(std::uint16_t /*address*/, std::uint8_t /*fblock*/,
                               std::uint8_t /*instance*/, std::uint16_t /*function*/,
                               std::uint32_t /*operation*/) {
    return 0;
  }
  virtual int shadow(std::uint8_t fblock, std::uint8_t instance, bool on) = 0;
  virtual int pump(int timeout_ms) = 0;
  virtual bool next(VmostMessage* message) = 0;
  virtual void close() = 0;
  virtual const std::string& error() const = 0;
};

// The only real MOST implementation. dlopen, connect, poll and processMessages
// all run on the caller's own worker thread, never on a Cinemo callback thread.
class EntryEvoVmostTransport : public VmostTransport {
 public:
  EntryEvoVmostTransport();
  EntryEvoVmostTransport(const std::string& socket_path,
                         const std::string& library_path);
  ~EntryEvoVmostTransport() override;

  bool open() override;
  int send(const VmostMessage& message) override;
  int flush_packetizer(std::uint16_t address, std::uint8_t fblock,
                       std::uint8_t instance, std::uint16_t function,
                       std::uint32_t operation) override;
  int shadow(std::uint8_t fblock, std::uint8_t instance, bool on) override;
  int pump(int timeout_ms) override;
  bool next(VmostMessage* message) override;
  void close() override;
  const std::string& error() const override { return error_; }

 private:
  using Callback = void (*)(void*, void*);
  struct OutMessage;

  static void received(void* raw, void* user);
  bool resolve_symbols();

  std::string socket_path_;
  std::string library_path_;
  std::string error_;
  void* library_ = nullptr;
  int fd_ = -1;
  bool connected_ = false;

  int (*connect_)(Callback, void*, int) = nullptr;
  int (*shadow_register_)(std::uint8_t, std::uint8_t) = nullptr;
  int (*shadow_deregister_)(std::uint8_t, std::uint8_t) = nullptr;
  int (*descriptor_get_)(int*) = nullptr;
  int (*process_messages_)() = nullptr;
  int (*disconnect_)() = nullptr;
  int (*send_)(void*) = nullptr;
  int (*packetizer_flush_)(std::uint16_t, std::uint8_t, std::uint8_t,
                           std::uint16_t, std::uint32_t) = nullptr;

  std::mutex mutex_;
  std::deque<VmostMessage> inbox_;
};

}  // namespace entryevo

#endif
