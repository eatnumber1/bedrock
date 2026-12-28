// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The daemon's termination-signal handlers (termination_signals.h): the rules
// of libfuse's fuse_set_signal_handlers and fuse_remove_signal_handlers (3.18.2
// lib/fuse_signals.c) that it keeps. That a handler takes no SA_RESTART is
// syscalls::sigaction's (syscalls_signals_test).
//
// Tests and no proof: what they check is what the kernel does with a signal
// once Install has set its action (it runs the handler, ends a wait, keeps an
// ignore). crux-llvm makes no system call and delivers no signal, so a proof
// would hold only of a stand-in's sigaction. None was written.

// include-cleaner attributes sigset_t to this header, not <signal.h>.
#include <bits/types/sigset_t.h>
// The SIG* names: include-cleaner looks for them in <signal.h>, not
// <csignal>.
// NOLINTNEXTLINE(modernize-deprecated-headers): the names' header.
#include <signal.h>
#include <sys/poll.h>

#include "bedrock/termination_signals.h"

#include <array>
#include <cerrno>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "absl/base/log_severity.h"
#include "absl/base/nullability.h"
#include "absl/cleanup/cleanup.h"
#include "absl/log/log_entry.h"
#include "absl/log/log_sink.h"
#include "absl/log/log_sink_registry.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/syscalls.h"
#include "bedrock/syscalls_process.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/wrapper_calls.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::testing::ElementsAre;

// The log lines at WARNING and above while it lives, each its severity's
// name, a space, then the text.
class WarningLines : public absl::LogSink {
 public:
  WarningLines() { absl::AddLogSink(this); }
  WarningLines(const WarningLines &) = delete;
  WarningLines &operator=(const WarningLines &) = delete;
  WarningLines(WarningLines &&) = delete;
  WarningLines &operator=(WarningLines &&) = delete;
  ~WarningLines() override { absl::RemoveLogSink(this); }
  void Send(const absl::LogEntry &entry) override {
    if (entry.log_severity() >= absl::LogSeverity::kWarning) {
      lines.push_back(absl::StrCat(absl::LogSeverityName(entry.log_severity()),
                                   " ", entry.text_message()));
    }
  }
  std::vector<std::string> lines;
};

// The sigaction call that fails, as for an invalid signal (EINVAL): the signal
// it is for, and which of the three calls TerminationSignals makes.
enum class SigactionFault { kNone, kRead, kInstall, kRestore };
SigactionFault g_sigaction_fault = SigactionFault::kNone;
int g_sigaction_fault_signal = 0;

// Whether the sigaction call of `sig` with `action` (null: it reads) is the
// one that fails.
bool SigactionFails(int sig, const struct sigaction *absl_nullable action) {
  if (g_sigaction_fault == SigactionFault::kNone ||
      sig != g_sigaction_fault_signal) {
    return false;
  }
  if (action == nullptr) return g_sigaction_fault == SigactionFault::kRead;
  return g_sigaction_fault == (action->sa_handler == SIG_DFL
                                   ? SigactionFault::kRestore
                                   : SigactionFault::kInstall);
}

}  // namespace
}  // namespace bedrock

extern "C" {
int __real_sigaction(int sig, const struct sigaction *absl_nullable act,
                     struct sigaction *absl_nullable old);
// The prototype of the function the linker's --wrap calls instead.
decltype(__real_sigaction) __wrap_sigaction;

// The call of an invalid signal, which the kernel refuses with EINVAL: the
// failure of sigaction(2) the way it happens, with no errno set here.
int __wrap_sigaction(int sig, const struct sigaction *absl_nullable act,
                     struct sigaction *absl_nullable old) {
  if (!bedrock::SigactionFails(sig, act)) {
    return __real_sigaction(sig, act, old);
  }
  [[gnu::section("dcfs_wrappers"),
    gnu::used]] static constinit bedrock::WrapperCalls
      calls asm("__dcfs_wrapper_calls_"
                "sigaction"){bedrock::WrapperScope::kScenario, ""};
  calls.Fired();
  return __real_sigaction(-1, act, old);
}
}

namespace bedrock {
namespace {

// The signals that end the daemon, and with them the one whose handler does
// nothing.
constexpr std::array kTermination = {SIGHUP, SIGINT, SIGTERM};
constexpr std::array kHandled = {SIGHUP, SIGINT, SIGTERM, SIGPIPE};

// Delivers `sig` to this thread: blocked, sent to the process, then
// unblocked, so its action is taken here before the unblock returns (the test
// makes no other thread, and a sanitizer runtime's blocks every signal).
void Deliver(int sig) {
  sigset_t set;
  sigemptyset(&set);
  sigaddset(&set, sig);
  ASSERT_OK_AND_ASSIGN(sigset_t before,
                       syscalls::pthread_sigmask_old(SIG_BLOCK, set));
  EXPECT_THAT(syscalls::kill(syscalls::getpid(), sig), IsOk());
  EXPECT_THAT(syscalls::pthread_sigmask(SIG_SETMASK, before), IsOk());
}

// Whether `sig` has a handler of its own: neither SIG_DFL nor SIG_IGN.
bool HasHandler(int sig) {
  absl::StatusOr<syscalls::SignalHandler> handler =
      syscalls::sigaction_handler(sig);
  EXPECT_THAT(handler, IsOk());
  return handler.ok() && *handler != SIG_DFL && *handler != SIG_IGN;
}

TEST(TerminationSignalsTest, EachTerminationSignalSetsTheFlag) {
  for (int sig : kTermination) {
    SCOPED_TRACE(absl::StrCat("signal ", sig));
    TerminationFlag flag;
    TerminationSignals handlers = TerminationSignals::Install(flag);
    // Else the signal's default action would end the test.
    ASSERT_TRUE(HasHandler(sig));
    EXPECT_FALSE(flag.IsSet());
    Deliver(sig);
    EXPECT_TRUE(flag.IsSet());
  }
}

// SIGPIPE's handler does nothing: it neither ends the process nor sets the
// flag. Not SIG_IGN, which would discard the signal when sent and leave a
// wait asleep.
TEST(TerminationSignalsTest, SigpipeHasAHandlerThatSetsNothing) {
  TerminationFlag flag;
  TerminationSignals handlers = TerminationSignals::Install(flag);
  ASSERT_TRUE(HasHandler(SIGPIPE));
  Deliver(SIGPIPE);
  EXPECT_FALSE(flag.IsSet());
}

// SIGPIPE ends a wait with EINTR. It is blocked, sent, and unblocked by the
// wait's own mask, so that it comes inside the wait (fs/select.c:do_poll, Linux
// v7.3-rc7). A wait that it did not end would last until the test's time limit.
TEST(TerminationSignalsTest, SigpipeEndsAWait) {
  TerminationFlag flag;
  TerminationSignals handlers = TerminationSignals::Install(flag);
  ASSERT_TRUE(HasHandler(SIGPIPE));
  sigset_t pipe;
  sigemptyset(&pipe);
  sigaddset(&pipe, SIGPIPE);
  ASSERT_OK_AND_ASSIGN(sigset_t before,
                       syscalls::pthread_sigmask_old(SIG_BLOCK, pipe));
  EXPECT_THAT(syscalls::kill(syscalls::getpid(), SIGPIPE), IsOk());
  int ready = ppoll(nullptr, 0, nullptr, &before);
  int error = errno;
  EXPECT_THAT(syscalls::pthread_sigmask(SIG_SETMASK, before), IsOk());
  EXPECT_EQ(ready, -1);
  EXPECT_EQ(error, EINTR);
  EXPECT_FALSE(flag.IsSet());
}

TEST(TerminationSignalsTest, TheEndPutsTheDefaultsBack) {
  TerminationFlag flag;
  {
    TerminationSignals handlers = TerminationSignals::Install(flag);
    for (int sig : kHandled) EXPECT_TRUE(HasHandler(sig)) << sig;
  }
  for (int sig : kHandled) {
    EXPECT_THAT(syscalls::sigaction_handler(sig), IsOkAndHolds(SIG_DFL)) << sig;
  }
}

// An ignore inherited through execve (nohup's SIGHUP) stays, during and
// after; the other signals get their handlers all the same.
TEST(TerminationSignalsTest, AnIgnoredSignalKeepsItsIgnore) {
  ASSERT_THAT(syscalls::sigaction(SIGHUP, SIG_IGN), IsOk());
  absl::Cleanup restore = [] {
    EXPECT_THAT(syscalls::sigaction(SIGHUP, SIG_DFL), IsOk());
  };
  TerminationFlag flag;
  {
    TerminationSignals handlers = TerminationSignals::Install(flag);
    EXPECT_THAT(syscalls::sigaction_handler(SIGHUP), IsOkAndHolds(SIG_IGN));
    for (int sig : {SIGINT, SIGTERM, SIGPIPE}) {
      EXPECT_TRUE(HasHandler(sig)) << sig;
    }
    Deliver(SIGHUP);
    EXPECT_FALSE(flag.IsSet());
  }
  EXPECT_THAT(syscalls::sigaction_handler(SIGHUP), IsOkAndHolds(SIG_IGN));
  EXPECT_THAT(syscalls::sigaction_handler(SIGTERM), IsOkAndHolds(SIG_DFL));
}

// The handlers set the flag of the installation there now, never an
// earlier one's.
TEST(TerminationSignalsTest, ASignalSetsTheCurrentInstallationsFlag) {
  TerminationFlag first;
  {
    TerminationSignals handlers = TerminationSignals::Install(first);
  }
  TerminationFlag second;
  TerminationSignals handlers = TerminationSignals::Install(second);
  ASSERT_TRUE(HasHandler(SIGTERM));
  Deliver(SIGTERM);
  EXPECT_FALSE(first.IsSet());
  EXPECT_TRUE(second.IsSet());
}

// A move hands the handlers over: the end of the object moved from changes
// nothing, the end of the one moved to puts the defaults back.
TEST(TerminationSignalsTest, AMovedInstallationEndsOnce) {
  TerminationFlag flag;
  std::optional<TerminationSignals> moved_to;
  {
    TerminationSignals handlers = TerminationSignals::Install(flag);
    moved_to.emplace(std::move(handlers));
  }
  ASSERT_TRUE(HasHandler(SIGTERM));
  Deliver(SIGTERM);
  EXPECT_TRUE(flag.IsSet());
  moved_to.reset();
  EXPECT_THAT(syscalls::sigaction_handler(SIGTERM), IsOkAndHolds(SIG_DFL));
}

// The signals of `flag` (TerminationFlag::signals), in order.
std::vector<int> SignalsOf(const TerminationFlag &flag) {
  std::vector<int> members;
  for (int sig : kHandled) {
    if (sigismember(&flag.signals(), sig) == 1) members.push_back(sig);
  }
  return members;
}

// The flag names the termination signals whose handler sets it while the
// installation lives (those a daemon's loop may block and read): not an
// ignored one, not SIGPIPE, and none once it ends.
TEST(TerminationSignalsTest, TheFlagNamesTheSignalsWhoseHandlerSetsIt) {
  {
    TerminationFlag flag;
    {
      TerminationSignals handlers = TerminationSignals::Install(flag);
      EXPECT_THAT(SignalsOf(flag), ElementsAre(SIGHUP, SIGINT, SIGTERM));
    }
    EXPECT_THAT(SignalsOf(flag), ::testing::IsEmpty());
  }
  ASSERT_THAT(syscalls::sigaction(SIGHUP, SIG_IGN), IsOk());
  absl::Cleanup restore = [] {
    EXPECT_THAT(syscalls::sigaction(SIGHUP, SIG_DFL), IsOk());
  };
  TerminationFlag flag;
  TerminationSignals handlers = TerminationSignals::Install(flag);
  EXPECT_THAT(SignalsOf(flag), ElementsAre(SIGINT, SIGTERM));
}

// While one installation lives, another installs nothing: its flag names no
// signal and is never set, the first's handlers stay and set the first's
// flag, and the second's end changes nothing. Fails if the second takes the
// handlers over (the first's end would then put the defaults back under
// it, or clear the flag its handlers set).
TEST(TerminationSignalsTest, ASecondInstallationWhileOneLivesInstallsNothing) {
  TerminationFlag first;
  TerminationSignals handlers = TerminationSignals::Install(first);
  TerminationFlag second;
  {
    TerminationSignals again = TerminationSignals::Install(second);
    EXPECT_THAT(SignalsOf(second), ::testing::IsEmpty());
  }
  ASSERT_TRUE(HasHandler(SIGTERM));
  Deliver(SIGTERM);
  EXPECT_TRUE(first.IsSet());
  EXPECT_FALSE(second.IsSet());
}

TEST(TerminationSignalsTest, AnActionThatCannotBeReadLeavesTheSignalAsItIs) {
  WarningLines log;
  TerminationFlag flag;
  g_sigaction_fault = SigactionFault::kRead;
  g_sigaction_fault_signal = SIGINT;
  {
    TerminationSignals handlers = TerminationSignals::Install(flag);
    g_sigaction_fault = SigactionFault::kNone;
    EXPECT_THAT(SignalsOf(flag), ElementsAre(SIGHUP, SIGTERM));
    EXPECT_FALSE(HasHandler(SIGINT));
    EXPECT_TRUE(HasHandler(SIGTERM));
  }
  ASSERT_EQ(log.lines.size(), 1);
  EXPECT_THAT(log.lines[0],
              ::testing::HasSubstr("the signal's action is unknown"));
}

TEST(TerminationSignalsTest, AHandlerThatCannotBeSetLeavesTheSignalAsItWas) {
  WarningLines log;
  TerminationFlag flag;
  g_sigaction_fault = SigactionFault::kInstall;
  g_sigaction_fault_signal = SIGTERM;
  {
    TerminationSignals handlers = TerminationSignals::Install(flag);
    g_sigaction_fault = SigactionFault::kNone;
    EXPECT_THAT(SignalsOf(flag), ElementsAre(SIGHUP, SIGINT));
    EXPECT_FALSE(HasHandler(SIGTERM));
    EXPECT_TRUE(HasHandler(SIGINT));
  }
  ASSERT_EQ(log.lines.size(), 1);
  EXPECT_THAT(log.lines[0], ::testing::HasSubstr("the signal has no handler"));
}

// A handler that stays (the restore fails) must not end the process when its
// signal comes: it finds no flag and does nothing.
TEST(TerminationSignalsTest, AHandlerThatStaysAfterTheEndSetsNothing) {
  WarningLines log;
  TerminationFlag flag;
  {
    TerminationSignals handlers = TerminationSignals::Install(flag);
    g_sigaction_fault = SigactionFault::kRestore;
    g_sigaction_fault_signal = SIGTERM;
  }
  g_sigaction_fault = SigactionFault::kNone;
  ASSERT_TRUE(HasHandler(SIGTERM));
  Deliver(SIGTERM);
  EXPECT_FALSE(flag.IsSet());
  EXPECT_THAT(syscalls::sigaction(SIGTERM, SIG_DFL), IsOk());
  ASSERT_EQ(log.lines.size(), 1);
  EXPECT_THAT(log.lines[0],
              ::testing::HasSubstr("the signal's handler stays installed"));
}

}  // namespace
}  // namespace bedrock
