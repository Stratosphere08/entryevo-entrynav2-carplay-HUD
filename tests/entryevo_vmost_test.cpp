#include <dlfcn.h>
#include <pthread.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <thread>

#include "entryevo_vmost.h"

namespace {

int failures = 0;
void check(bool condition, const char* name) {
  if (!condition) {
    ++failures;
    std::cerr << "FAIL: " << name << '\n';
  }
}

void noop_signal(int) {}

struct RawMessage {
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

RawMessage raw_message() {
  RawMessage raw = {};
  raw.address = 0x1234;
  raw.fblock = 0x82;
  raw.instance = 0;
  raw.function = 0x0c04;
  raw.operation = entryevo::kMostOpResultAck;
  raw.length = 3;
  static const std::uint8_t data[] = {0, 5, 1};
  raw.data = data;
  return raw;
}

void codec() {
  RawMessage raw = raw_message();
  entryevo::VmostMessage decoded;
  check(entryevo::parse_vmost_message(&raw, &decoded) &&
            decoded.address == 0x1234 && decoded.fblock == 0x82 &&
            decoded.function == 0x0c04 && decoded.data.size() == 3 &&
            decoded.data[2] == 1,
        "native prefix decodes without packed casts");
  raw.length = 4097;
  check(!entryevo::parse_vmost_message(&raw, &decoded),
        "oversize input rejected");
  raw = raw_message();
  raw.operation = 16;
  check(!entryevo::parse_vmost_message(&raw, &decoded),
        "invalid operation rejected");
  raw = raw_message();
  raw.data = nullptr;
  check(!entryevo::parse_vmost_message(&raw, &decoded),
        "null nonempty payload rejected");
  raw.length = 0;
  check(entryevo::parse_vmost_message(&raw, &decoded) && decoded.data.empty(),
        "empty null payload accepted");
  check(!entryevo::parse_vmost_message(nullptr, &decoded) &&
            !entryevo::parse_vmost_message(&raw, nullptr),
        "null structure arguments rejected");
}

void transport() {
  const char* const socket_path = "build/fake-vmost.sock";
  const char* const log_path = "build/fake-vmost.log";
  unlink(socket_path);
  std::remove(log_path);
  const int server = socket(AF_UNIX, SOCK_STREAM, 0);
  check(server >= 0, "test socket created");
  sockaddr_un address = {};
  address.sun_family = AF_UNIX;
  std::strncpy(address.sun_path, socket_path, sizeof(address.sun_path) - 1);
  check(bind(server, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0,
        "test socket bound");
  setenv("ENTRYEVO_FAKE_VMOST_LOG", log_path, 1);

  entryevo::EntryEvoVmostTransport missing("build/not-a-socket",
                                            "./build/libfake_vmostclient.so");
  check(!missing.open(), "missing daemon socket fails before dlopen");

  setenv("ENTRYEVO_FAKE_CONNECT_RC", "-13", 1);
  entryevo::EntryEvoVmostTransport refused(
      socket_path, "./build/libfake_vmostclient.so");
  check(!refused.open() &&
            refused.error().find("vmostConnect rc=-13") != std::string::npos,
        "connection refusal retains its exact return code");
  unsetenv("ENTRYEVO_FAKE_CONNECT_RC");

  entryevo::EntryEvoVmostTransport transport(
      socket_path, "./build/libfake_vmostclient.so");
  check(transport.open() && transport.open(), "idempotent open");
  entryevo::VmostMessage sent;
  sent.address = 0x3456;
  sent.fblock = 0x82;
  sent.instance = 0;
  sent.function = 0x0c04;
  sent.operation = entryevo::kMostOpStartResultAck;
  sent.data = {0, 5};
  check(transport.send(sent) == 0, "24-byte message accepted");
  sent.channel = 4;
  check(transport.send(sent) == 0, "explicit MOST transmit type forwarded");
  sent.data.resize(4097);
  check(transport.send(sent) < 0, "oversize output rejected");
  sent.data.clear();
  sent.operation = 16;
  check(transport.send(sent) < 0, "invalid output operation rejected");
  check(transport.shadow(0x82, 0, true) == 0 &&
            transport.shadow(0x82, 0, false) == 0,
        "shadow lifecycle forwarded");
  check(transport.pump(0) == 0, "bounded poll without input");
  struct sigaction action = {};
  struct sigaction previous = {};
  action.sa_handler = noop_signal;
  sigemptyset(&action.sa_mask);
  action.sa_flags = 0;
  const int installed = sigaction(SIGUSR1, &action, &previous);
  check(installed == 0, "signal interruption test installed");
  if (installed == 0) {
    const pthread_t caller = pthread_self();
    std::thread interrupter([caller] {
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
      (void)pthread_kill(caller, SIGUSR1);
    });
    const int interrupted = transport.pump(200);
    interrupter.join();
    check(interrupted == 0, "EINTR is retryable instead of disabling MOST");
    (void)sigaction(SIGUSR1, &previous, NULL);
  }
  transport.close();
  check(transport.send(sent) < 0 && transport.pump(0) < 0,
        "closed transport rejects work");
#ifdef RTLD_NOLOAD
  void* const retained = dlopen("./build/libfake_vmostclient.so",
                                RTLD_NOW | RTLD_LOCAL | RTLD_NOLOAD);
  check(retained != nullptr, "close retains library until process exit");
  if (retained != nullptr) dlclose(retained);
#endif
  check(transport.open(), "closed transport reopens retained library");
  transport.close();

  std::ifstream input(log_path);
  const std::string log((std::istreambuf_iterator<char>(input)),
                        std::istreambuf_iterator<char>());
  check(log.find("send 3456 82 00 0c04 6 2 0 00 05") != std::string::npos &&
            log.find("send 3456 82 00 0c04 6 2 4 00 05") !=
                std::string::npos,
        "fake library observed default and explicit ARM32 transmit types");
  check(log.find("register 82 00") != std::string::npos &&
            log.find("deregister 82 00") != std::string::npos &&
            log.find("disconnect") != std::string::npos,
        "registration and disconnect recorded");
  close(server);
  unlink(socket_path);
  unsetenv("ENTRYEVO_FAKE_VMOST_LOG");
}

}  // namespace

int main() {
  codec();
  transport();
  if (failures == 0) std::cout << "PASS EntryEvo vmost ABI and transport\n";
  return failures == 0 ? 0 : 1;
}
