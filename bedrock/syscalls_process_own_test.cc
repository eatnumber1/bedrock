// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The wait of syscalls_process.h's calls by a process of their own. A seccomp
// user notification (seccomp_unotify(2)) holds a system call until the test
// answers it.
#include <linux/seccomp.h>
// include-cleaner looks for kill's signals in <signal.h>, not <csignal>.
// NOLINTNEXTLINE(modernize-deprecated-headers): the signals' header
#include <signal.h>
// include-cleaner looks for the W* macros in <stdlib.h>, not <cstdlib>.
// NOLINTNEXTLINE(modernize-deprecated-headers): the macros' header
#include <stdlib.h>
#include <sys/inotify.h>
#include <sys/syscall.h>
#include <sys/types.h>

#include <atomic>
#include <cerrno>
#include <functional>
#include <future>
#include <thread>
#include <utility>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "bedrock/fd.h"
#include "bedrock/status.h"
#include "bedrock/syscalls.h"
#include "bedrock/syscalls_process.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/syscalls_extra.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;

// Whether a watch of / by a process of its own succeeds, on an inotify
// instance of its own.
absl::Status WatchTheRoot() {
  absl::StatusOr<FileDescriptor> inotify = syscalls::inotify_init1(0);
  if (!inotify.ok()) return inotify.status();
  std::atomic<pid_t> caller = 0;
  return syscalls::inotify_add_watch_in_own_process(*inotify, "/", IN_CREATE,
                                                    caller)
      .status();
}

// A child whose watch waits, and the descriptor that answers it.
struct HeldChild {
  absl::StatusOr<FileDescriptor> listener = FileDescriptor();
  absl::StatusOr<pid_t> pid = 0;
};

// The filter is the calling thread's, and so its child's.
void ForkUnderNotification(HeldChild &child) {
  child.listener = NotifyAtSyscall(SYS_inotify_add_watch);
  child.pid = syscalls::fork();
  if (child.pid.ok() && *child.pid == 0) {
    syscalls::_exit(WatchTheRoot().ok() ? 0 : 1);
  }
}

// A stop signal stops the threads of a process. The one that waits for the
// process that calls must stop too, or waitpid(2) with WUNTRACED, as a shell
// after Ctrl-Z, waits until that call ends.
//
// No proof, and none tried: the proofs have neither a second process nor the
// kernel's signals.
TEST(SyscallsProcessOwnTest, TheCallerStopsWhileTheProcessCalls) {
  HeldChild child;
  std::thread(ForkUnderNotification, std::ref(child)).join();
  ASSERT_THAT(child.listener, IsOk());
  ASSERT_THAT(child.pid, IsOk());
  ASSERT_OK_AND_ASSIGN(seccomp_notif call,
                       ReceiveNotification(*child.listener));
  // The call that waits is not the child's own.
  EXPECT_NE(static_cast<pid_t>(call.pid), *child.pid);
  ASSERT_THAT(syscalls::kill(*child.pid, SIGSTOP), IsOk());
  int status = 0;
  // Does not return while the child cannot stop: the test's limit shows it.
  ASSERT_THAT(syscalls::waitpid(*child.pid, &status, WUNTRACED),
              IsOkAndHolds(*child.pid));
  EXPECT_EQ(WSTOPSIG(status), SIGSTOP) << status;
  ASSERT_THAT(syscalls::kill(*child.pid, SIGCONT), IsOk());
  ASSERT_THAT(AnswerNotification(*child.listener, call.id, 0), IsOk());
  ASSERT_THAT(syscalls::waitpid(*child.pid, &status, 0),
              IsOkAndHolds(*child.pid));
  EXPECT_EQ(status, 0);  // exited with 0
}

// Watches with each wait4 of this thread held, and the watch of the process
// that calls, and expects ECHILD.
void WatchWithHeldCalls(std::promise<FileDescriptor> &handed) {
  absl::StatusOr<FileDescriptor> listener =
      NotifyAtSyscall(SYS_wait4, SYS_inotify_add_watch);
  ASSERT_THAT(listener, IsOk());
  handed.set_value(*std::move(listener));
  EXPECT_EQ(StatusToErrno(WatchTheRoot()), ECHILD);
}

// While the process that calls may still run, on the caller's stack, no error
// of the wait lets the caller go: not EINTR, not a refusal and not ECHILD. Once
// it is gone, here because another thread has reaped it, ECHILD alone does.
// errno is shared with that process. No test of an ECHILD that it writes
// between the caller's wait and its reading errno: that is a race.
//
// No proof, and none tried, as above.
TEST(SyscallsProcessOwnTest, TheWaitIsRepeatedUntilTheProcessIsGone) {
  std::promise<FileDescriptor> handed;
  std::thread caller(WatchWithHeldCalls, std::ref(handed));
  FileDescriptor listener = handed.get_future().get();
  // The process's watch and the caller's first wait, in either order.
  ASSERT_OK_AND_ASSIGN(seccomp_notif watch, ReceiveNotification(listener));
  ASSERT_OK_AND_ASSIGN(seccomp_notif wait, ReceiveNotification(listener));
  if (watch.data.nr == SYS_wait4) std::swap(watch, wait);
  for (int error : {ECHILD, EINTR, EPERM}) {
    ASSERT_THAT(AnswerNotification(listener, wait.id, error), IsOk());
    // Does not return if the caller has: the test's limit shows it.
    ASSERT_OK_AND_ASSIGN(wait, ReceiveNotification(listener));
  }
  ASSERT_THAT(AnswerNotification(listener, watch.id, 0), IsOk());
  auto helper = static_cast<pid_t>(wait.data.args[0]);
  int status = 0;
  EXPECT_THAT(syscalls::waitpid(helper, &status, static_cast<int>(__WCLONE)),
              IsOkAndHolds(helper));
  ASSERT_THAT(AnswerNotification(listener, wait.id, EINTR), IsOk());
  ASSERT_OK_AND_ASSIGN(wait, ReceiveNotification(listener));
  ASSERT_THAT(AnswerNotification(listener, wait.id, 0), IsOk());
  caller.join();
}

}  // namespace
}  // namespace bedrock
