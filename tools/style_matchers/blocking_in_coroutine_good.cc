// Known-good input of blocking_in_coroutine.query: calls that may block
// outside a coroutine, or carried out elsewhere, or on purpose, and calls that
// never wait.
#include "absl/synchronization/mutex.h"
#include "tools/style_matchers/testonly/coroutines.h"

namespace dcfs {

int NoCoroutine(int fd, absl::Mutex &mutex) {
  absl::MutexLock lock(mutex);
  return bedrock::syscalls::read(fd);
}

co::Task Awaited(int fd) { co_return co_await co::syscalls::read(fd); }

co::Task Elsewhere(int fd, absl::Mutex &mutex, int &writer) {
  int total = co_await co::Blocking([&] {
    absl::MutexLock lock(mutex);
    return bedrock::syscalls::read(fd);
  });
  total += co_await co::OnRing(
      "read", [](int &entry) { entry = 1; },
      [&] { return bedrock::syscalls::read(fd); });
  total += co_await co::Blocking(
      writer, [&] { return bedrock::syscalls::read(fd); });
  co_return total;
}

co::Task OnPurpose(int fd) {
  co_return bedrock::BlockOnPurpose(
      "a pipe that the caller has seen to be readable",
      [&] { return bedrock::syscalls::read(fd); });
}

co::Task NeverWaits(absl::Mutex &mutex) {
  if (mutex.try_lock()) mutex.unlock();
  co_return static_cast<int>(bedrock::syscalls::getuid());
}

}  // namespace dcfs
