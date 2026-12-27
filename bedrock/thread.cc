// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/thread.h"

// include-cleaner looks for pthread_t and pthread_attr_t here, not in
// <pthread.h>.
#include <bits/pthreadtypes.h>
#include <pthread.h>
#include <sched.h>

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "absl/base/nullability.h"
#include "absl/cleanup/cleanup.h"
#include "absl/functional/any_invocable.h"
#include "absl/status/statusor.h"
#include "bedrock/status.h"

namespace bedrock {
namespace {

// The kernel's TASK_COMM_LEN less the final zero byte.
constexpr size_t kLongestName = 15;

// What the new thread takes over.
struct Beginning {
  std::string name;
  absl::AnyInvocable<void() &&> body;
};

void *absl_nullable Run(void *absl_nonnull argument) {
  std::unique_ptr<Beginning> beginning(static_cast<Beginning *>(argument));
  LogIfFailed(ErrnoToStatus(::pthread_setname_np(::pthread_self(),
                                                 beginning->name.c_str()),
                            "pthread_setname_np"),
              "A thread's name");
  std::move(beginning->body)();
  return nullptr;
}

}  // namespace

absl::StatusOr<Thread> Thread::Start(Options options,
                                     absl::AnyInvocable<void() &&> body) {
  if (options.name.size() > kLongestName) {
    return InvalidArgumentErrorBuilder()
           << "A thread's name is longer than " << kLongestName
           << " bytes: " << options.name;
  }
  pthread_attr_t attributes = {};
  int error = ::pthread_attr_init(&attributes);
  if (error != 0) return ErrnoToStatus(error, "pthread_attr_init");
  absl::Cleanup destroy = [&attributes] {
    LogIfFailed(ErrnoToStatus(::pthread_attr_destroy(&attributes),
                              "pthread_attr_destroy"),
                "The memory of a thread's attributes");
  };
  if (options.affinity.has_value()) {
    error = ::pthread_attr_setaffinity_np(&attributes, sizeof(cpu_set_t),
                                          &*options.affinity);
    if (error != 0) return ErrnoToStatus(error, "pthread_attr_setaffinity_np");
  }
  Beginning *absl_nonnull passed =
      std::make_unique<Beginning>(
          Beginning{.name = std::move(options.name), .body = std::move(body)})
          .release();
  pthread_t thread = 0;
  error = ::pthread_create(&thread, &attributes, &Run, passed);
  if (error != 0) {
    std::unique_ptr<Beginning> not_taken(passed);
    return ErrnoToStatus(error, "pthread_create");
  }
  return Thread(thread);
}

Thread::Thread(Thread &&other) noexcept
    : thread_(std::exchange(other.thread_, std::nullopt)) {}

Thread::~Thread() {
  if (!thread_.has_value()) return;
  LogIfFailed(ErrnoToStatus(::pthread_join(*thread_, nullptr), "pthread_join"),
              "The wait for a thread's end");
}

}  // namespace bedrock
