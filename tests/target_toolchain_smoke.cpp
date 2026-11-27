#include <atomic>
#include <cstdint>
#include <thread>

int main() {
  std::atomic<std::uint32_t> value(0);
  std::thread worker([&value] { value.store(42); });
  worker.join();
  return sizeof(void*) == 4 && value.load() == 42 ? 0 : 1;
}
