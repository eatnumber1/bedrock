// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_THREAD_H_
#define BEDROCK_THREAD_H_

#include <pthread.h>
#include <sched.h>

#include <optional>
#include <string>

#include "absl/functional/any_invocable.h"
#include "absl/status/statusor.h"

namespace bedrock {

// A thread, where one that cannot start is a status: std::thread ends the
// process then, in a build without exceptions.
class [[nodiscard]] Thread {
 public:
  struct Options {
    // What debuggers and /proc/<pid>/task/<tid>/comm call it. The kernel keeps
    // 15 bytes, and a longer name is INVALID_ARGUMENT.
    std::string name;
    // The CPUs it runs on, its first instruction included. Without a value,
    // those of the caller.
    std::optional<cpu_set_t> affinity = std::nullopt;
  };

  // pthread_create(3): runs `body` on a new thread, which has the caller's
  // signal mask. EINVAL when the process may use no CPU of `affinity`, EAGAIN
  // at a limit on threads. `body` has not run then.
  static absl::StatusOr<Thread> Start(Options options,
                                      absl::AnyInvocable<void() &&> body);

  Thread(Thread &&other) noexcept;
  Thread &operator=(Thread &&) = delete;
  Thread(const Thread &) = delete;
  Thread &operator=(const Thread &) = delete;
  // Waits until `body` has returned and is destroyed. Not on the thread itself.
  ~Thread();

 private:
  explicit Thread(pthread_t thread) : thread_(thread) {}

  // Empty once moved from.
  std::optional<pthread_t> thread_;
};

}  // namespace bedrock

#endif  // BEDROCK_THREAD_H_
