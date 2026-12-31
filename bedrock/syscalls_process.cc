// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/syscalls_process.h"

// include-cleaner attributes sigset_t to this header, not <signal.h>.
#include <bits/types/sigset_t.h>
#include <bits/types/struct_sched_param.h>
#include <linux/close_range.h>
#include <linux/sched.h>  // struct clone_args
#include <sched.h>
#include <signal.h>
#include <spawn.h>
// include-cleaner looks for _Exit in <stdlib.h>, not <cstdlib>.
// NOLINTNEXTLINE(modernize-deprecated-headers): the function's header
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <array>
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/container/fixed_array.h"
#include "absl/functional/function_ref.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/escape.h"
#include "bedrock/fd.h"
#include "bedrock/fd_raw.h"
#include "bedrock/status.h"
#include "bedrock/syscalls.h"

namespace bedrock::syscalls {

absl::StatusOr<pid_t> fork() {
  pid_t pid = ::fork();
  if (pid == -1) return ErrnoToStatus(errno, "fork");
  return pid;
}

absl::StatusOr<pid_t> clone3(std::span<const pid_t> set_tid) {
  struct clone_args args{};
  args.exit_signal = SIGCHLD;
  args.set_tid = reinterpret_cast<uintptr_t>(set_tid.data());
  args.set_tid_size = set_tid.size();
  auto pid = static_cast<pid_t>(::syscall(SYS_clone3, &args, sizeof(args)));
  if (pid == -1) return ErrnoToStatus(errno, "clone3");
  return pid;
}

namespace {

// The null-ended array of C strings the exec family and posix_spawn take;
// the strings stay `text`'s: those calls take a mutable array and do not
// change what it points to.
absl::FixedArray<char *> CStringArray(std::span<const std::string> text) {
  absl::FixedArray<char *> pointers(text.size() + 1);
  for (size_t i = 0; i < text.size(); ++i) {
    pointers[i] = const_cast<char *>(text[i].c_str());
  }
  pointers[text.size()] = nullptr;
  return pointers;
}

}  // namespace

absl::Status execv(std::string_view path, std::span<const std::string> argv) {
  const std::string path_str(path);
  absl::FixedArray<char *> args = CStringArray(argv);
  ::execv(path_str.c_str(), args.data());
  return ErrnoToStatus(errno, absl::StrCat("execv(", path, ")"));
}

absl::Status execve(std::string_view path, std::span<const std::string> argv,
                    std::span<const std::string> envp) {
  std::string path_str(path);
  absl::FixedArray<char *> args = CStringArray(argv);
  absl::FixedArray<char *> environment = CStringArray(envp);
  ::execve(path_str.c_str(), args.data(), environment.data());
  return ErrnoToStatus(errno, absl::StrCat("execve(", path, ")"));
}

// What ExecPlan holds: the strings and, over them, the arrays execve takes.
struct ExecPlan::Image {
  Image(std::string_view path_in, std::span<const std::string> argv_in,
        std::span<const std::string> envp_in, std::string_view directory_in)
      : path(path_in),
        directory(directory_in),
        argv(argv_in.begin(), argv_in.end()),
        envp(envp_in.begin(), envp_in.end()) {
    for (std::string &entry : argv) argv_pointers.push_back(entry.data());
    argv_pointers.push_back(nullptr);
    for (std::string &entry : envp) envp_pointers.push_back(entry.data());
    envp_pointers.push_back(nullptr);
  }

  std::string path;
  std::string directory;
  std::vector<std::string> argv;
  std::vector<std::string> envp;
  std::vector<char *> argv_pointers;
  std::vector<char *> envp_pointers;
};

ExecPlan::ExecPlan(std::string_view path, std::span<const std::string> argv,
                   std::span<const std::string> envp,
                   std::string_view directory)
    : image_(std::make_unique<Image>(path, argv, envp, directory)) {}

ExecPlan::~ExecPlan() = default;

int ExecPlan::Enter() const {
  if (image_->directory.empty()) return 0;
  return ::chdir(image_->directory.c_str()) == 0 ? 0 : errno;
}

int ExecPlan::Exec() const {
  ::execve(image_->path.c_str(), image_->argv_pointers.data(),
           image_->envp_pointers.data());
  return errno;
}

absl::StatusOr<pid_t> posix_spawn(std::string_view path,
                                  std::span<const SpawnAction> actions,
                                  std::span<const std::string> argv,
                                  std::span<const std::string> envp) {
  posix_spawn_file_actions_t file_actions;
  // glibc's posix_spawn_file_actions_init only zeroes the object and returns 0,
  // so its result needs no check.
  int error = posix_spawn_file_actions_init(&file_actions);
  for (const SpawnAction &action : actions) {
    switch (action.kind) {
      case SpawnAction::Kind::kChdir:
        error = posix_spawn_file_actions_addchdir_np(&file_actions,
                                                     action.path.c_str());
        break;
      case SpawnAction::Kind::kOpen:
        error = posix_spawn_file_actions_addopen(&file_actions, action.target,
                                                 action.path.c_str(),
                                                 action.flags, action.mode);
        break;
      case SpawnAction::Kind::kDup2:
        error = posix_spawn_file_actions_adddup2(&file_actions, action.source,
                                                 action.target);
        break;
    }
    if (error != 0) break;
  }
  pid_t pid = 0;
  if (error == 0) {
    std::string path_str(path);
    absl::FixedArray<char *> args = CStringArray(argv);
    absl::FixedArray<char *> environment = CStringArray(envp);
    error = ::posix_spawn(&pid, path_str.c_str(), &file_actions, nullptr,
                          args.data(), environment.data());
  }
  posix_spawn_file_actions_destroy(&file_actions);
  if (error != 0) {
    return ErrnoToStatus(error, absl::StrCat("posix_spawn(", path, ")"));
  }
  return pid;
}

absl::StatusOr<pid_t> waitpid(pid_t pid, int *status, int options) {
  pid_t rc = ::waitpid(pid, status, options);
  if (rc == -1) return ErrnoToStatus(errno, absl::StrCat("waitpid(", pid, ")"));
  return rc;
}

absl::StatusOr<WaitIdResult> waitid(pid_t pid, int options) {
  // Zeroed, so that si_pid stays 0 when WNOHANG finds nothing (waitid(2)).
  // siginfo_t, P_PID and si_pid come from <signal.h> and <sys/wait.h>, both
  // included; include-cleaner's symbol map has no entry for them.
  // NOLINTBEGIN(misc-include-cleaner)
  siginfo_t info{};
  if (::waitid(P_PID, static_cast<id_t>(pid), &info, options) == -1) {
    return ErrnoToStatus(errno, absl::StrCat("waitid(", pid, ")"));
  }
  return WaitIdResult{
      .pid = info.si_pid, .code = info.si_code, .status = info.si_status};
  // NOLINTEND(misc-include-cleaner)
}

// clone(2), by the name that ThreadSanitizer does not intercept: its own
// wrapper takes the child's memory for a copy.
int clone_of_glibc(int (&body)(void *absl_nonnull), void *absl_nonnull stack,
                   int flags, void *absl_nullable argument, ...) asm("__clone");

namespace {

constexpr int kNone = -1;

struct OwnCall {
  // One system call and nothing else: if the caller was killed, a lock of its
  // memory, such as the allocator's, may be held for ever.
  absl::FunctionRef<int64_t()> &call;
  // The one descriptor that the process has, or kNone.
  int kept = kNone;
  std::atomic<pid_t> &caller;
  int64_t result = 0;
  int error = 0;
};

// Gives the process a table of its own with none but `kept` in it.
bool CloseAllBut(int kept) {
  // With CLOSE_RANGE_UNSHARE it copies no descriptor first that it closes.
  if (::syscall(SYS_close_range, static_cast<unsigned>(kept + 1), ~0U,
                CLOSE_RANGE_UNSHARE) == -1) {
    return false;
  }
  return kept <= 0 || ::syscall(SYS_close_range, 0U,
                                static_cast<unsigned>(kept - 1), 0U) == 0;
}

// What the process does. System calls alone, as OwnCall::call.
int MakeOwnCall(void *absl_nonnull argument) {
  OwnCall &call = *static_cast<OwnCall *>(argument);
  if (!CloseAllBut(call.kept)) {
    call.error = errno;
    return 0;
  }
  call.caller = static_cast<pid_t>(::syscall(SYS_gettid));
  call.result = call.call();
  if (call.result == -1) call.error = errno;
  return 0;
}

// Runs MakeOwnCall(&call) in a process on `stack`, waits until that is gone and
// returns its PID, or -1. `error`: 0, or errno of clone or wait4 (ECHILD).
//
// Not as vfork(2), whose wait lets no stop in. The process has this thread's
// thread-local storage, so nothing here is instrumented, and nothing between
// clone and wait4 touches that or is intercepted. It shares errno: if a call of
// each fails at once, either can read the other's error. So errno alone does
// not say that the process is gone.
// UBSan's checks need the second attribute.
[[clang::disable_sanitizer_instrumentation, clang::no_sanitize("undefined"),
  gnu::noinline]]
pid_t RunAndWait(std::byte *absl_nonnull stack, OwnCall &call, int &status,
                 int &error) {
  // No std::atomic: under a sanitizer its functions are calls of code that has
  // the instrumentation.
  pid_t lives = 1;
  // Without an exit signal only a wait with __WCLONE finds it. The two null
  // arguments are parent_tid and tls, which these flags do not use.
  pid_t pid = clone_of_glibc(MakeOwnCall, stack,
                             CLONE_VM | CLONE_FILES | CLONE_CHILD_CLEARTID,
                             &call, nullptr, nullptr, &lives);
  if (pid == -1) {
    error = errno;
    return pid;
  }
  // The process is on the caller's stack, so only its end ends this. The kernel
  // zeroes `lives` once it has left the memory, killed or not (kernel/fork.c:
  // mm_release, Linux v7.3-rc7). That is read first: then nobody else writes
  // errno. ECHILD then says that it was reaped, as by another thread's wait
  // with __WALL; if it is the error of its own call, this leaves a zombie.
  int64_t waited = 0;
  do {
    waited = ::syscall(SYS_wait4, pid, &status, static_cast<int>(__WCLONE),
                       nullptr);
  } while (waited == -1 &&
           (__atomic_load_n(&lives, __ATOMIC_SEQ_CST) != 0 || errno != ECHILD));
  error = waited == -1 ? ECHILD : 0;
  return pid;
}

// Has a process of its own make `call`, and returns what that returns. `what`
// names it in an error.
absl::StatusOr<int64_t> InOwnProcess(std::string_view what, int kept,
                                     std::atomic<pid_t> &caller,
                                     absl::FunctionRef<int64_t()> made) {
  OwnCall call = {.call = made, .kept = kept, .caller = caller};
  constexpr size_t kStackAlignment = 16;  // of the x86-64 and arm64 ABIs
  // chosen: far more than four system calls take, with a sanitizer too.
  constexpr size_t kStackSize = 16 * size_t{1024};
  alignas(kStackAlignment) std::array<std::byte, kStackSize> stack = {};
  // A handler of the process would run in both.
  sigset_t all = {};
  sigfillset(&all);
  ASSIGN_OR_RETURN(sigset_t mask, pthread_sigmask_old(SIG_BLOCK, all));
  int status = 0;
  int error = 0;
  pid_t pid = RunAndWait(std::to_address(stack.end()), call, status, error);
  absl::Status waited = absl::OkStatus();
  if (pid == -1) {
    call.error = error;
  } else if (error != 0) {
    waited = ErrnoToStatus(error, absl::StrCat("waitpid(", pid, ")"));
  }
  caller = 0;
  RETURN_IF_ERROR(pthread_sigmask(SIG_SETMASK, mask));
  RETURN_IF_ERROR(waited);
  if (status != 0) call.error = EINTR;
  if (call.error != 0) {
    return ErrnoToStatus(call.error, absl::StrCat(what, " by process ", pid));
  }
  return call.result;
}

}  // namespace

absl::StatusOr<int> inotify_add_watch_in_own_process(
    const FileDescriptor &fd, std::string_view path, uint32_t mask,
    std::atomic<pid_t> &caller) {
  int inotify = FdAccess::Get(fd);
  std::string path_str(path);
  ASSIGN_OR_RETURN(
      int64_t watch,
      InOwnProcess(absl::StrCat("inotify_add_watch(", EscapeBytes(path), ")"),
                   inotify, caller, [&]() -> int64_t {
                     return ::syscall(SYS_inotify_add_watch, inotify,
                                      path_str.c_str(), mask);
                   }));
  return static_cast<int>(watch);
}

#ifdef SYS_ustat

absl::StatusOr<struct ustat> ustat_in_own_process(dev_t dev,
                                                  std::atomic<pid_t> &caller) {
  struct ustat answer = {};
  // The kernel's number of a device is the low half of glibc's (makedev(3)).
  RETURN_IF_ERROR(InOwnProcess(absl::StrCat("ustat(", dev, ")"), kNone, caller,
                               [&]() -> int64_t {
                                 return ::syscall(SYS_ustat,
                                                  static_cast<uint32_t>(dev),
                                                  &answer);
                               })
                      .status());
  return answer;
}

#endif  // SYS_ustat

absl::Status kill(pid_t pid, int sig) {
  if (::kill(pid, sig) == -1) {
    return ErrnoToStatus(errno, absl::StrCat("kill(", pid, ", ", sig, ")"));
  }
  return absl::OkStatus();
}

absl::StatusOr<FileDescriptor> socket(int domain, int type, int protocol) {
  int fd = ::socket(domain, type | SOCK_CLOEXEC, protocol);
  if (fd == -1) return ErrnoToStatus(errno, "socket");
  return FdAccess::Wrap(fd);
}

absl::Status bind(const FileDescriptor &fd, const sockaddr &address,
                  socklen_t length) {
  if (::bind(FdAccess::Get(fd), &address, length) == -1) {
    return ErrnoToStatus(errno, absl::StrCat("bind(", FdAccess::Get(fd), ")"));
  }
  return absl::OkStatus();
}

absl::Status connect(const FileDescriptor &fd, const sockaddr &address,
                     socklen_t length) {
  if (::connect(FdAccess::Get(fd), &address, length) == -1) {
    return ErrnoToStatus(errno,
                         absl::StrCat("connect(", FdAccess::Get(fd), ")"));
  }
  return absl::OkStatus();
}

absl::Status dup2(const FileDescriptor &oldfd, int newfd) {
  if (::dup2(FdAccess::Get(oldfd), newfd) == -1) {
    return ErrnoToStatus(
        errno, absl::StrCat("dup2(", FdAccess::Get(oldfd), ", ", newfd, ")"));
  }
  return absl::OkStatus();
}

absl::Status dup2(const FileDescriptor &oldfd, const FileDescriptor &newfd) {
  return dup2(oldfd, FdAccess::Get(newfd));
}

absl::Status pause() {
  ::pause();
  return ErrnoToStatus(errno, "pause");
}

absl::Status sched_setaffinity(pid_t pid, const cpu_set_t &mask) {
  if (::sched_setaffinity(pid, sizeof(mask), &mask) == -1) {
    return ErrnoToStatus(errno, absl::StrCat("sched_setaffinity(", pid, ")"));
  }
  return absl::OkStatus();
}

absl::Status shutdown(const FileDescriptor &fd, int how) {
  if (::shutdown(FdAccess::Get(fd), how) == -1) {
    return ErrnoToStatus(errno, absl::StrCat("shutdown(", how, ")"));
  }
  return absl::OkStatus();
}

absl::StatusOr<cpu_set_t> sched_getaffinity(pid_t pid) {
  cpu_set_t mask = {};
  if (::sched_getaffinity(pid, sizeof(mask), &mask) == -1) {
    return ErrnoToStatus(errno, absl::StrCat("sched_getaffinity(", pid, ")"));
  }
  return mask;
}

int sched_getcpu() { return ::sched_getcpu(); }

absl::Status sched_setscheduler(pid_t pid, int policy, int priority) {
  struct sched_param param = {.sched_priority = priority};
  if (::sched_setscheduler(pid, policy, &param) == -1) {
    return ErrnoToStatus(errno, absl::StrCat("sched_setscheduler(", pid, ")"));
  }
  return absl::OkStatus();
}

void _exit(int status) { ::_exit(status); }

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wreserved-identifier"
void _Exit(int status) { ::_Exit(status); }
#pragma clang diagnostic pop

}  // namespace bedrock::syscalls
