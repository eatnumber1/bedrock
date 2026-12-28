// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof tried: threads, a pipe and a fork are the kernel's, and crux has
// none.
// //bedrock/log_proof proves what the buffer keeps. Not tested: that no line of
// another thread is missed while the log is made or ends, as nothing can wait
// for that moment.
#include "bedrock/background_log.h"

// include-cleaner attributes sigset_t to this header, not <signal.h>.
#include <bits/types/sigset_t.h>
#include <fcntl.h>
#include <semaphore.h>
// NOLINTNEXTLINE(modernize-deprecated-headers): the names' header.
#include <signal.h>
#include <sys/socket.h>
#include <sys/types.h>

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/log_severity.h"
#include "absl/base/nullability.h"
#include "absl/log/globals.h"
#include "absl/log/initialize.h"
#include "absl/log/log.h"
#include "absl/log/log_sink_registry.h"
#include "absl/status/status_macros.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_split.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/fd.h"
#include "bedrock/subprocess.h"
#include "bedrock/syscalls.h"
#include "bedrock/syscalls_process.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/syscalls_extra.h"
#include "bedrock/thread.h"
#include "bedrock/whole_file.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::testing::AllOf;
using ::testing::ContainsRegex;
using ::testing::EndsWith;
using ::testing::Eq;
using ::testing::Gt;
using ::testing::HasSubstr;
using ::testing::Ne;
using ::testing::Not;

constexpr uint64_t kLines = 2000;
// More of these than a socket and both buffers have room for.
constexpr size_t kLongLine = 1000;
// These are more than a socket has room for, and all fit into a buffer.
constexpr uint64_t kFewerLines = 230;
constexpr int kSignals = 100;

// Both ends of a log: what is written to `in` is read from `out`.
struct Ends {
  FileDescriptor in;
  FileDescriptor out;
};
absl::StatusOr<Ends> MakeEnds() {
  ASSIGN_OR_RETURN(auto pair, syscalls::socketpair(AF_UNIX, SOCK_STREAM, 0));
  return Ends{.in = std::move(pair.first), .out = std::move(pair.second)};
}

TEST(BackgroundLogTest, WritesTheLinesThatStderrWouldHaveHad) {
  absl::ScopedStderrThreshold least(absl::LogSeverityAtLeast::kWarning);
  ASSERT_OK_AND_ASSIGN(Ends ends, MakeEnds());
  {
    ASSERT_OK_AND_ASSIGN(auto log, BackgroundLog::Start(ends.in));
    EXPECT_THAT(absl::StderrThreshold(),
                Eq(absl::LogSeverityAtLeast::kInfinity));
    LOG(WARNING) << "the first";
    LOG(INFO) << "beneath the threshold";
    LOG(ERROR) << "the second";
  }
  EXPECT_THAT(absl::StderrThreshold(), Eq(absl::LogSeverityAtLeast::kWarning));
  LOG(ERROR) << "after its end";
  ends.in = FileDescriptor();
  EXPECT_THAT(ReadAll(ends.out),
              IsOkAndHolds(AllOf(ContainsRegex("W.*the first\nE.*the second\n"),
                                 Not(HasSubstr("threshold")),
                                 Not(HasSubstr("its end")))));
}

TEST(BackgroundLogTest, FlushWaitsUntilTheLinesAreWritten) {
  ASSERT_OK_AND_ASSIGN(FileDescriptor file, MemfdCreate("log", 0));
  ASSERT_OK_AND_ASSIGN(auto log, BackgroundLog::Start(file));
  LOG(ERROR) << "a line";
  absl::FlushLogSinks();
  EXPECT_THAT(ReadFileToString(ProcFdPath(file)),
              IsOkAndHolds(HasSubstr("a line\n")));
  // With nothing to write it returns too.
  absl::FlushLogSinks();
}

void LogLongLines(uint64_t count) {
  for (uint64_t i = 0; i < count; ++i) {
    LOG(ERROR) << std::string(kLongLine, '=');
  }
}

void ReadInto(std::string &read, const FileDescriptor &from) {
  ASSERT_OK_AND_ASSIGN(read, ReadAll(from));
}

// Ends the log while its other end is read, and gives what was read.
std::string ReadToTheEnd(absl_nonnull std::unique_ptr<BackgroundLog> log,
                         Ends &ends) {
  std::string read;
  {
    absl::StatusOr<Thread> reader =
        Thread::Start({.name = "reader"}, [&] { ReadInto(read, ends.out); });
    EXPECT_THAT(reader, IsOk());
    log.reset();
    ends.in = FileDescriptor();
  }
  return read;
}

struct Counts {
  uint64_t whole = 0;
  uint64_t lost = 0;
};
// How many long lines a log has, and how many it says are lost. Any other line
// is a failure.
Counts CountLongLines(std::string_view log) {
  Counts counts;
  for (std::string_view line : absl::StrSplit(log, '\n', absl::SkipEmpty())) {
    if (absl::EndsWith(line, std::string(kLongLine, '='))) {
      ++counts.whole;
      continue;
    }
    std::vector<std::string_view> words = absl::StrSplit(line, ' ');
    uint64_t lost = 0;
    EXPECT_TRUE(absl::SimpleAtoi(words.front(), &lost)) << line;
    counts.lost += lost;
  }
  return counts;
}

// Whether the other end of the log makes a write wait or fail.
class BackgroundLogFullTest : public ::testing::TestWithParam<int> {};

// Nobody reads while it logs, so a LOG that waited would wait forever.
// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(BackgroundLogFullTest, DoesNotWaitForAReaderAndSaysWhatIsLost) {
  ASSERT_OK_AND_ASSIGN(Ends ends, MakeEnds());
  ASSERT_THAT(syscalls::fcntl<F_SETFL>(ends.in, GetParam()), IsOk());
  ASSERT_OK_AND_ASSIGN(auto log, BackgroundLog::Start(ends.in));
  LogLongLines(kLines);
  Counts counts = CountLongLines(ReadToTheEnd(std::move(log), ends));
  EXPECT_THAT(counts.lost, Gt(0));
  EXPECT_THAT(counts.whole + counts.lost, Eq(kLines));
}

// Posted once for each signal that was handled.
sem_t &Handled() {
  static sem_t handled = [] {
    sem_t none;
    sem_init(&none, /*pshared=*/0, /*value=*/0);
    return none;
  }();
  return handled;
}

// A handler without SA_RESTART interrupts the write.
// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(BackgroundLogFullTest, LosesNothingThatFitsNorToASignal) {
  ASSERT_OK_AND_ASSIGN(Ends ends, MakeEnds());
  ASSERT_THAT(syscalls::fcntl<F_SETFL>(ends.in, GetParam()), IsOk());
  ASSERT_THAT(syscalls::sigaction(SIGUSR1, [](int) { sem_post(&Handled()); }),
              IsOk());
  sigset_t usr1;
  sigemptyset(&usr1);
  sigaddset(&usr1, SIGUSR1);
  // An earlier test may have blocked it.
  ASSERT_THAT(syscalls::pthread_sigmask(SIG_UNBLOCK, usr1), IsOk());
  ASSERT_OK_AND_ASSIGN(auto log, BackgroundLog::Start(ends.in));
  // From here on the log's thread is the only one that takes it.
  ASSERT_THAT(syscalls::pthread_sigmask(SIG_BLOCK, usr1), IsOk());
  LogLongLines(kFewerLines);
  for (int i = 0; i < kSignals; ++i) {
    ASSERT_THAT(syscalls::kill(syscalls::getpid(), SIGUSR1), IsOk());
    while (sem_wait(&Handled()) != 0) {
    }
  }
  Counts counts = CountLongLines(ReadToTheEnd(std::move(log), ends));
  EXPECT_THAT(counts.whole, Eq(kFewerLines));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(Ends, BackgroundLogFullTest,
                         ::testing::Values(0, O_NONBLOCK));

TEST(BackgroundLogTest, SaysLaterWhatItCouldNotWrite) {
  ASSERT_OK_AND_ASSIGN(FileDescriptor to,
                       syscalls::open("/dev/full", O_WRONLY));
  ASSERT_OK_AND_ASSIGN(auto log, BackgroundLog::Start(to));
  LOG(ERROR) << "a line that cannot be written";
  absl::FlushLogSinks();
  ASSERT_OK_AND_ASSIGN(FileDescriptor file, MemfdCreate("log", 0));
  ASSERT_THAT(syscalls::dup2(file, to), IsOk());
  LOG(ERROR) << "a line that can";
  absl::FlushLogSinks();
  EXPECT_THAT(ReadFileToString(ProcFdPath(file)),
              IsOkAndHolds(EndsWith("a line that can\n"
                                    "1 lines of the log are lost\n")));
}

TEST(BackgroundLogTest, AChildAfterForkWritesItsOwnLines) {
  ASSERT_OK_AND_ASSIGN(Ends ends, MakeEnds());
  ASSERT_OK_AND_ASSIGN(auto log, BackgroundLog::Start(ends.in));
  // gtest's EXPECT_EXIT expands to an unbraced if.
  // NOLINTNEXTLINE(readability-inconsistent-ifelse-braces)
  EXPECT_EXIT(
      {
        LOG(ERROR) << "from the child";
        absl::FlushLogSinks();
        // An exit that saves what a coverage run counted.
        // NOLINTNEXTLINE(concurrency-mt-unsafe): the child has one thread.
        std::exit(0);
      },
      ::testing::ExitedWithCode(0), "");
  log.reset();
  ends.in = FileDescriptor();
  EXPECT_THAT(ReadAll(ends.out), IsOkAndHolds(HasSubstr("from the child\n")));
}

// The parent's thread waits for a reader, and has more to write.
TEST(BackgroundLogTest, AFlushInAChildAfterForkDoesNotWait) {
  ASSERT_OK_AND_ASSIGN(Ends ends, MakeEnds());
  ASSERT_OK_AND_ASSIGN(auto log, BackgroundLog::Start(ends.in));
  LogLongLines(kLines);
  // gtest's EXPECT_EXIT expands to an unbraced if.
  // NOLINTNEXTLINE(readability-inconsistent-ifelse-braces)
  EXPECT_EXIT(
      {
        absl::FlushLogSinks();
        // An exit that saves what a coverage run counted.
        // NOLINTNEXTLINE(concurrency-mt-unsafe): the child has one thread.
        std::exit(0);
      },
      ::testing::ExitedWithCode(0), "");
  ReadToTheEnd(std::move(log), ends);
}

// `logged` gets a byte when the lines are logged.
void DieBehindLongLines(const FileDescriptor &to,
                        const FileDescriptor &logged) {
  // Without it Abseil writes every line to stderr itself.
  absl::InitializeLog();
  absl::StatusOr<std::unique_ptr<BackgroundLog>> log = BackgroundLog::Start(to);
  if (!log.ok()) {
    ADD_FAILURE() << log.status();
    return;
  }
  LogLongLines(kFewerLines);
  EXPECT_THAT(BackingWrite(logged, "!", 1), IsOkAndHolds(1));
  LOG(FATAL) << "the end";
}

// Copies what comes from `ends.out` to `file`, once `from` has a byte. In a
// child: a thread of the test would keep ThreadSanitizer from starting one in
// the program that dies.
absl::StatusOr<pid_t> CopyInAChild(Ends &ends, const FileDescriptor &from,
                                   const FileDescriptor &file) {
  ASSIGN_OR_RETURN(pid_t child, syscalls::fork());
  if (child != 0) return child;
  ends.in = FileDescriptor();
  char byte = 0;
  bool ready = BackingRead(from, &byte, 1).ok();
  absl::StatusOr<std::string> read = ReadAll(ends.out);
  bool written =
      ready && read.ok() && WriteStringToFile(ProcFdPath(file), *read).ok();
  syscalls::_exit(written ? 0 : 1);
}

// Writes to `to` until it has room for nothing more.
void FillUp(const FileDescriptor &to) {
  ASSERT_THAT(syscalls::fcntl<F_SETFL>(to, O_NONBLOCK), IsOk());
  std::string filler(kLongLine, '.');
  while (BackingWrite(to, filler.data(), filler.size()).ok()) {
  }
  ASSERT_THAT(syscalls::fcntl<F_SETFL>(to, 0), IsOk());
}

// The socket is full, so none of the lines before it is written yet.
TEST(BackgroundLogTest, AFatalLineComesBehindThoseBeforeIt) {
  ASSERT_OK_AND_ASSIGN(Ends ends, MakeEnds());
  FillUp(ends.in);
  ASSERT_OK_AND_ASSIGN(Ends logged, MakeEnds());
  ASSERT_OK_AND_ASSIGN(FileDescriptor file, MemfdCreate("read", 0));
  ASSERT_OK_AND_ASSIGN(pid_t reader, CopyInAChild(ends, logged.out, file));
  // gtest's EXPECT_DEATH expands to an unbraced if.
  // NOLINTNEXTLINE(readability-inconsistent-ifelse-braces)
  EXPECT_DEATH(DieBehindLongLines(ends.in, logged.in), "");
  ends.in = FileDescriptor();
  int status = 0;
  ASSERT_THAT(syscalls::waitpid(reader, &status, 0), IsOkAndHolds(reader));
  ASSERT_THAT(status, Eq(0));
  ASSERT_OK_AND_ASSIGN(std::string read, ReadFileToString(ProcFdPath(file)));
  size_t end = read.find("the end\n");
  ASSERT_THAT(end, Ne(std::string::npos));
  EXPECT_THAT(absl::c_count(read.substr(0, end), '\n'), Eq(kFewerLines));
  EXPECT_THAT(read.substr(end), HasSubstr("stack trace"));
}

}  // namespace
}  // namespace bedrock
