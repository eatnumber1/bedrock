// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The C library's calls that bedrock/subprocess.cc makes, through the wrappers
// of bedrock/syscalls.cc and bedrock/syscalls_process.cc, for crux-llvm: each
// checks that what it was given is what belongs there, answers in any of the
// ways that it may, and keeps what the proofs look at (processes.h). errno is
// any number after a call that did not fail, as POSIX has it.
//
// Narrower than the real ones: either no close fails or each does (what comes
// of one close is in syscalls_proof_test.cc); a read gives two bytes at most;
// and a run ends within the polls, reads and waits that its test allows, which
// also says whether closes, polls, signals and the wait may fail (Processes).
#include <bits/types/sigset_t.h>
#include <linux/prctl.h>
// SIGKILL is of this header.
// NOLINTNEXTLINE(modernize-deprecated-headers): the header of a macro
#include <signal.h>
#include <sys/poll.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <source_location>
#include <span>
#include <string_view>
#include <utility>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "bedrock/proof/crucible.h"
#include "bedrock/proof/proved_test.h"
#include "bedrock/span_of.h"
#include "bedrock/syscalls_proof/processes.h"

namespace bedrock {
namespace {

constexpr uint32_t kMaxErrno = 4095;  // include/linux/err.h (Linux v6.18)

int g_errno __asm__("proof_errno");

// This run is none of those that are proved.
void LeaveOut(bool condition) {
  CrucibleAssume(static_cast<uint8_t>(!condition), __FILE__, __LINE__);
}

// The call fails, with any errno.
int Fails() {
  uint32_t error = Any32UpTo("errno", kMaxErrno);
  LeaveOut(error == 0);
  g_errno = static_cast<int>(error);
  return -1;
}
int Succeeds(int answer) {
  g_errno = static_cast<int>(Any32("errno of a success"));
  return answer;
}
// The call fails or is done.
int Done() { return Either("fails") ? Fails() : Succeeds(0); }

// The call fails, and the run with it: nothing more is exchanged after it.
int FailsTheRun() {
  Check(g_processes.failure == 0, "one failure ends the run");
  int answer = Fails();
  g_processes.failure = g_errno;
  return answer;
}

size_t PlaceOf(int fd) { return static_cast<size_t>(fd - kFirstDescriptor); }
bool IsOpen(int fd) {
  return fd >= kFirstDescriptor && PlaceOf(fd) < g_processes.made &&
         g_processes.open[PlaceOf(fd)];
}

int NewDescriptor() {
  size_t place = g_processes.made;
  Check(place < kMostDescriptors, "no more descriptors than expected");
  ++g_processes.made;
  ++g_processes.left_open;
  g_processes.open[place] = true;
  return kFirstDescriptor + static_cast<int>(place);
}

// Whether any of the descriptors that `which` marks is open.
bool AnyOpen(std::span<const bool> which) {
  for (size_t i = 0; i < g_processes.made; ++i) {
    if (which[i] && g_processes.open[i]) return true;
  }
  return false;
}

// A child that is waited for alone must be able to end.
void CheckChildCanEnd() {
  Check(!AnyOpen(g_processes.childs_end),
        "no end of the child is left with its parent");
  Check(g_processes.failure == 0 || !AnyOpen(g_processes.stream),
        "no wait for a child that waits for its parent");
  Check(!IsOpen(g_processes.input_end), "the child reads the end of its input");
}

// Checks what is polled, and whether one of the streams is.
bool LooksAtPolled(std::span<const struct pollfd> polled) {
  bool exchange = false;
  bool any = false;
  for (const struct pollfd &one : polled) {
    if (one.fd == -1) continue;
    any = true;
    if (one.fd == kSignalFd) continue;
    Check(IsOpen(one.fd), "a poll of an open descriptor");
    if (g_processes.stream[PlaceOf(one.fd)]) exchange = true;
  }
  Check(any, "a poll that something can end");
  bool input_is_done = g_processes.child_reads_no_more ||
                       g_processes.sent == g_processes.input.size();
  Check(!input_is_done || !IsOpen(g_processes.input_end),
        "an input that was sent is ended before the next poll");
  if (!exchange) CheckChildCanEnd();
  return exchange;
}

// A step that the child takes before the program runs. One that fails keeps it
// from running.
int ChildStep() {
  Check(g_processes.child, "a step of the child alone");
  int done = Done();
  if (done != 0) g_processes.refused = true;
  return done;
}
// The steps to another user come in this order.
void StepFrom(IdentityStep before, IdentityStep step) {
  Check(g_processes.identity == before, "the steps in their order");
  g_processes.identity = step;
}

}  // namespace

// NOLINTBEGIN(misc-use-internal-linkage): the linker resolves these names, as
// the C library's (the `__asm__` of each).
int *absl_nonnull ErrnoLocation() __asm__("__errno_location");
int *absl_nonnull ErrnoLocation() { return &g_errno; }

int LibcClose(int fd) __asm__("close");
int LibcClose(int fd) {
  Check(IsOpen(fd), "a close of an open descriptor");
  g_processes.open[PlaceOf(fd)] = false;
  --g_processes.left_open;
  return g_processes.closes_fail ? Fails() : Succeeds(0);
}

int LibcSocketpair(int domain, int type, int protocol,
                   int *absl_nonnull fds) __asm__("socketpair");
int LibcSocketpair(int domain, int type, int protocol, int *absl_nonnull fds) {
  Check(domain == AF_UNIX && type == (SOCK_STREAM | SOCK_CLOEXEC) &&
            protocol == 0,
        "a pair of streams that a program does not inherit");
  if (Either("no pair")) return FailsTheRun();
  std::span<int> pair = SpanOf(fds, 2);
  pair[0] = NewDescriptor();
  g_processes.stream[PlaceOf(pair[0])] = true;
  pair[1] = NewDescriptor();
  g_processes.childs_end[PlaceOf(pair[1])] = true;
  return Succeeds(0);
}

pid_t LibcGetpid() __asm__("getpid");
pid_t LibcGetpid() { return kCallerPid; }
pid_t LibcFork() __asm__("fork");
pid_t LibcFork() {
  if (g_processes.child) {
    g_processes.forked = true;
    return Succeeds(0);
  }
  if (Either("no child")) return FailsTheRun();
  g_processes.forked = true;
  return Succeeds(kChildPid);
}

int64_t LibcPidfdOpen(pid_t pid,
                      unsigned int flags) __asm__("proof_pidfd_open");
int64_t LibcPidfdOpen(pid_t pid, unsigned int flags) {
  Check(pid == kChildPid && flags == 0 && !g_processes.waited,
        "a pidfd of the child");
  if (Either("no pidfd")) {
    g_processes.to_kill = true;
    return FailsTheRun();
  }
  return Succeeds(NewDescriptor());
}
int LibcKill(pid_t pid, int signal) __asm__("kill");
int LibcKill(pid_t pid, int signal) {
  Check(pid == kChildPid && signal == SIGKILL && !g_processes.waited,
        "a kill of the child before it is waited for");
  g_processes.killed = true;
  return Done();
}

// As the kernel does with no time limit, it answers when one is ready or when
// it fails. A poll of a stream is part of the exchange, whose failure is the
// run's.
int LibcPoll(struct pollfd *absl_nonnull fds, nfds_t count,
             int timeout) __asm__("poll");
int LibcPoll(struct pollfd *absl_nonnull fds, nfds_t count, int timeout) {
  LeaveOut(g_processes.polls == g_processes.most_polls);
  ++g_processes.polls;
  Check(timeout == -1, "a wait with no time limit");
  std::span<struct pollfd> polled = SpanOf(fds, count);
  bool exchange = LooksAtPolled(polled);
  if (g_processes.polls_fail && Either("a poll cut short")) {
    g_errno = EINTR;
    return -1;
  }
  if (g_processes.polls_fail && Either("no poll")) {
    int answer = exchange ? FailsTheRun() : Fails();
    LeaveOut(g_errno == EINTR);
    return answer;
  }
  int ready = 0;
  for (struct pollfd &one : polled) {
    one.revents = 0;
    if (one.fd == -1 || !Either("ready")) continue;
    one.revents = static_cast<int16_t>(Any32("revents"));
    LeaveOut(one.revents == 0);
    ++ready;
  }
  LeaveOut(ready == 0);
  return Succeeds(ready);
}

ssize_t LibcRead(int fd, void *absl_nonnull buffer,
                 size_t count) __asm__("read");
ssize_t LibcRead(int fd, void *absl_nonnull buffer, size_t count) {
  if (fd == kSignalFd) {
    Check(count == sizeof(struct signalfd_siginfo), "room for one signal");
    if (g_processes.signals_fail && Either("no signal")) return Fails();
    g_processes.signal = static_cast<int>(Any32("signal"));
    static_cast<struct signalfd_siginfo *>(buffer)->ssi_signo =
        static_cast<uint32_t>(g_processes.signal);
    ++g_processes.signals;
    return Succeeds(sizeof(struct signalfd_siginfo));
  }
  LeaveOut(g_processes.reads == g_processes.most_reads);
  ++g_processes.reads;
  Check(IsOpen(fd) && fd == g_processes.output_end, "a read of the output");
  Check(!g_processes.output_ended, "no read after the end");
  if (Either("no read")) return FailsTheRun();
  constexpr size_t kMostBytes = 2;
  Check(count >= kMostBytes, "a read with room");
  int bytes = 0;
  if (!Either("the end")) {
    bytes = g_processes.most_bytes == 1 || Either("one byte") ? 1 : 2;
  }
  if (bytes == 0) g_processes.output_ended = true;
  for (char &one :
       SpanOf(static_cast<char *>(buffer), static_cast<size_t>(bytes))) {
    one = static_cast<char>(Any32("byte"));
    g_processes.output[g_processes.output_size] = one;
    ++g_processes.output_size;
  }
  return Succeeds(bytes);
}

ssize_t LibcSend(int fd, const void *absl_nonnull buffer, size_t count,
                 int flags) __asm__("send");
ssize_t LibcSend(int fd, const void *absl_nonnull buffer, size_t count,
                 int flags) {
  Check(IsOpen(fd) && fd == g_processes.input_end, "a send of the input");
  Check(flags == (MSG_NOSIGNAL | MSG_DONTWAIT), "a send that does not wait");
  std::string_view rest = g_processes.input.substr(g_processes.sent);
  Check(!rest.empty() && buffer == rest.data() && count == rest.size(),
        "the rest of the input");
  if (Either("the child reads no more")) {
    g_processes.child_reads_no_more = true;
    g_errno = Either("reset") ? ECONNRESET : EPIPE;
    return -1;
  }
  if (Either("no send")) {
    int answer = FailsTheRun();
    LeaveOut(g_errno == EPIPE || g_errno == ECONNRESET);
    return answer;
  }
  int bytes = count == 1 || Either("one byte") ? 1 : 2;
  g_processes.sent += static_cast<size_t>(bytes);
  return Succeeds(bytes);
}

int LibcShutdown(int fd, int how) __asm__("shutdown");
int LibcShutdown(int fd, int how) {
  Check(IsOpen(fd) && fd == g_processes.output_end && how == SHUT_RD,
        "an end of the output");
  return Either("no shutdown") ? FailsTheRun() : Succeeds(0);
}

int64_t LibcPidfdSendSignal(
    int fd, int signal, const void *absl_nullable info,
    unsigned int flags) __asm__("proof_pidfd_send_signal");
int64_t LibcPidfdSendSignal(int fd, int signal, const void *absl_nullable info,
                            unsigned int flags) {
  Check(IsOpen(fd) && !g_processes.stream[PlaceOf(fd)] && info == nullptr &&
            flags == 0 && !g_processes.waited,
        "a signal to the child");
  Check(g_processes.signals == 1 && signal == g_processes.signal,
        "the signal that was read, once");
  g_processes.signals = 0;
  ++g_processes.sent_on;
  return g_processes.signals_fail ? Done() : Succeeds(0);
}

pid_t LibcWaitpid(pid_t pid, int *absl_nonnull status,
                  int options) __asm__("waitpid");
pid_t LibcWaitpid(pid_t pid, int *absl_nonnull status, int options) {
  LeaveOut(g_processes.waits == g_processes.most_waits);
  ++g_processes.waits;
  Check(pid == kChildPid && options == 0 && g_processes.forked &&
            !g_processes.waited,
        "a wait for the child, until it has ended");
  CheckChildCanEnd();
  if (Either("a wait cut short")) {
    g_errno = EINTR;
    return -1;
  }
  g_processes.waited = true;
  if (g_processes.wait_fails && Either("no wait")) {
    int answer = Fails();
    LeaveOut(g_errno == EINTR);
    // It is the one that the caller gets, whatever failed before it.
    g_processes.failure = g_errno;
    return answer;
  }
  g_processes.wait_status = static_cast<int>(Any32("wait status"));
  *status = g_processes.wait_status;
  return Succeeds(kChildPid);
}

int LibcDup2(int fd, int as) __asm__("dup2");
int LibcDup2(int fd, int as) {
  Check(g_processes.child && IsOpen(fd) &&
            g_processes.childs_end[PlaceOf(fd)] && as >= STDIN_FILENO &&
            as <= STDERR_FILENO,
        "an end of the child's as one of its first three");
  if (Either("not redirected")) {
    g_processes.not_redirected = true;
    return Fails();
  }
  ChildStreams &streams = g_processes.streams;
  if (as == STDIN_FILENO) streams.input = fd;
  if (as == STDOUT_FILENO) streams.output = fd;
  if (as == STDERR_FILENO) streams.error = fd;
  return Succeeds(as);
}
int LibcChdir(const void *absl_nonnull path) __asm__("chdir");
int LibcChdir(const void *absl_nonnull path) {
  std::span<const char> text = SpanOf(static_cast<const char *>(path), 2);
  Check(text[0] == 'd' && text[1] == '\0', "the directory");
  Check(g_processes.identity == IdentityStep::kNone,
        "the directory is entered before the change of user");
  g_processes.entered = true;
  return ChildStep();
}
int LibcSigemptyset(sigset_t *absl_nonnull set) __asm__("sigemptyset");
int LibcSigemptyset(sigset_t *absl_nonnull set) {
  *set = {};
  return 0;
}
// Its answer is the errno itself.
int LibcPthreadSigmask(int how, const sigset_t *absl_nonnull set,
                       void *absl_nullable) __asm__("pthread_sigmask");
int LibcPthreadSigmask(int how, const sigset_t *absl_nonnull set,
                       void *absl_nullable) {
  Check(how == SIG_SETMASK && set->__val[0] == 0, "no signal is blocked");
  g_processes.unblocked = true;
  return ChildStep() == 0 ? 0 : g_errno;
}
int64_t LibcSetgroups(size_t count,
                      const void *absl_nullable) __asm__("proof_setgroups");
int64_t LibcSetgroups(size_t count, const void *absl_nullable) {
  Check(count == 0, "no supplementary group");
  StepFrom(IdentityStep::kNone, IdentityStep::kGroups);
  return ChildStep();
}
int64_t LibcSetresgid(gid_t real, gid_t effective,
                      gid_t saved) __asm__("proof_setresgid");
int64_t LibcSetresgid(gid_t real, gid_t effective, gid_t saved) {
  Check(real == kChildGid && effective == kChildGid && saved == kChildGid,
        "the group of the setting");
  StepFrom(IdentityStep::kGroups, IdentityStep::kGroup);
  return ChildStep();
}
int64_t LibcSetresuid(uid_t real, uid_t effective,
                      uid_t saved) __asm__("proof_setresuid");
int64_t LibcSetresuid(uid_t real, uid_t effective, uid_t saved) {
  Check(real == kChildUid && effective == kChildUid && saved == kChildUid,
        "the user of the setting");
  StepFrom(IdentityStep::kGroup, IdentityStep::kUser);
  return ChildStep();
}
int LibcPrctl(int option, uint64_t argument, uint64_t, uint64_t,
              uint64_t) __asm__("proof_prctl");
int LibcPrctl(int option, uint64_t argument, uint64_t, uint64_t, uint64_t) {
  Check(option == PR_SET_PDEATHSIG && std::cmp_equal(argument, SIGKILL),
        "a kill when the caller ends");
  StepFrom(IdentityStep::kUser, IdentityStep::kEndsWithCaller);
  return ChildStep();
}
pid_t LibcGetppid() __asm__("getppid");
pid_t LibcGetppid() {
  StepFrom(IdentityStep::kEndsWithCaller, IdentityStep::kCallerIsThere);
  if (!Either("the caller has ended")) return kCallerPid;
  g_processes.refused = true;
  return 1;
}
int LibcExecve(const void *absl_nonnull path, const void *absl_nonnull,
               const void *absl_nonnull) __asm__("execve");
int LibcExecve(const void *absl_nonnull path, const void *absl_nonnull,
               const void *absl_nonnull) {
  std::span<const char> text = SpanOf(static_cast<const char *>(path), 2);
  Check(g_processes.child && text[0] == 'p' && text[1] == '\0', "the program");
  g_processes.checks->runs();
  g_processes.refused = true;
  return Fails();
}
void LibcExit(int status) __asm__("_exit");
void LibcExit(int status) {
  Check(g_processes.child, "an end of the child alone");
  g_processes.checks->ends(status);
  LeaveOut(true);
}

// std::string's step to a larger place on the heap, which libc++ has compiled
// alone (its __grow_by, <string>, LLVM 22): what a long string is made of
// there.
struct LongText {
  size_t room_and_long;  // the bytes of the place, an even number, and 1
  size_t size;
  void *absl_nonnull data;
};
void GrowBy(LongText *absl_nonnull text, size_t old_room, size_t more, size_t old_size, size_t copied, size_t deleted, size_t added) __asm__(
    "_ZNSt3__112basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEE9__grow_"
    "byEmmmmmm");
void GrowBy(LongText *absl_nonnull text, size_t old_room, size_t more,
            size_t old_size, size_t copied, size_t deleted, size_t added) {
  Check(copied == old_size && deleted == 0 && added == 0,
        "a string that grows at its end");
  bool was_long = (text->room_and_long & 1) != 0;
  // A short one is behind the byte of its size.
  std::span<char> old =
      was_long ? SpanOf(static_cast<char *>(text->data), copied)
               : SpanOf(reinterpret_cast<char *>(text), copied + 1).subspan(1);
  size_t room = (old_room + more + 2) & ~size_t{1};
  std::span<char> place =
      SpanOf(static_cast<char *>(::operator new(room)), room);
  std::ranges::copy(old, place.begin());
  if (was_long) ::operator delete(text->data);
  *text = {.room_and_long = room | 1, .size = old_size, .data = place.data()};
}

// absl::FailedPreconditionError, by which the child refuses, without its text:
// beside //bedrock/proof's errno_stubs.cc, which keep a status in one number.
absl::Status RefusedWithoutText(std::string_view, std::source_location) __asm__(
    "_ZN4absl12lts_2026081715status_internal13MakeErrorImplILi9EEENS0_6StatusE"
    "NSt3__117basic_string_viewIcNS4_11char_traitsIcEEEENS4_15source_location"
    "E");
absl::Status RefusedWithoutText(std::string_view, std::source_location) {
  return {absl::StatusCode::kFailedPrecondition, ""};
}
// NOLINTEND(misc-use-internal-linkage)

}  // namespace bedrock
