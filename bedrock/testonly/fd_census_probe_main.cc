// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, and none tried: this helper binary runs live gtest cases in a
// child process against the real Linux /proc filesystem and address sanitizer,
// which crux-llvm cannot execute.
// Child test binary driven by fd_census_test to exercise FdCensusListener end
// to end in a real process (leaks, clean runs, descriptor reuse, SetUpTestSuite
// lifetimes, inherited descriptors, and concurrent threads).
#include <fcntl.h>
#include <sys/types.h>
#include <unistd.h>

#include <atomic>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#include "absl/base/attributes.h"
#include "absl/base/no_destructor.h"
#include "absl/log/check.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/synchronization/notification.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/fd.h"
#include "bedrock/syscalls.h"
#include "bedrock/syscalls_environment.h"
#include "bedrock/testonly/syscalls_extra.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

constexpr mode_t kProbeFileMode = 0600;

std::string TempDir() {
  std::optional<std::string> dir = syscalls::getenv("TEST_TMPDIR");
  CHECK(dir.has_value());
  return *dir;
}

// Distinct, uninlined frame so ASan stack recording tests can assert the
// caller appears in the leak report.
ABSL_ATTRIBUTE_NOINLINE FileDescriptor OpenLeakedFileForStackTest() {
  std::string path = absl::StrCat(TempDir(), "/fd_census_leaked_file");
  absl::StatusOr<FileDescriptor> fd = BackingOpenat(
      DirFd::kCwd, path, O_CREAT | O_RDWR | O_TRUNC, kProbeFileMode);
  CHECK_OK(fd);
  return std::move(*fd);
}

TEST(Probe, Clean) {
  absl::StatusOr<FileDescriptor> fd = syscalls::open("/dev/null", O_RDONLY);
  CHECK_OK(fd);
}

TEST(Probe, WaitForStdinEof) {
  // Writes a readiness line to stdout, then blocks until stdin reaches EOF so
  // the parent can inspect /proc/<pid>/fd after exec with only 0, 1 and 2.
  constexpr std::string_view kReady = "READY\n";
  CHECK_OK(
      BackingWrite(BorrowedFd(STDOUT_FILENO).get(), kReady.data(), kReady.size())
          .status());
  char buf = 0;
  CHECK_OK(BackingRead(BorrowedFd(STDIN_FILENO).get(), &buf, 1).status());
}

TEST(Probe, LeaksDescriptor) {
  FileDescriptor fd = OpenLeakedFileForStackTest();
  std::move(fd).Leak();
}

TEST(Probe, JoinedThreadLeakIsCaught) {
  std::thread worker([] {
    FileDescriptor fd = OpenLeakedFileForStackTest();
    std::move(fd).Leak();
  });
  worker.join();
}

// Holds a descriptor opened in SetUpTestSuite so tests can close it or reuse
// its number for another open file.
class SuiteWithPreexisting : public ::testing::Test {
 protected:
  static void SetUpTestSuite() {
    std::string path = absl::StrCat(TempDir(), "/fd_census_preexisting_a");
    absl::StatusOr<FileDescriptor> fd = BackingOpenat(
        DirFd::kCwd, path, O_CREAT | O_RDWR | O_TRUNC, kProbeFileMode);
    CHECK_OK(fd);
    Preexisting() = std::move(*fd);
  }

  static void TearDownTestSuite() { Preexisting().reset(); }

  static std::optional<FileDescriptor> &Preexisting() {
    static absl::NoDestructor<std::optional<FileDescriptor>> held;
    return *held;
  }
};

TEST_F(SuiteWithPreexisting, ClosesPreexistingDescriptor) {
  std::optional<FileDescriptor> &held = Preexisting();
  if (!held.has_value()) {
    ADD_FAILURE() << "preexisting descriptor missing";
    return;
  }
  CHECK_OK(held->Close());
  held.reset();
}

TEST_F(SuiteWithPreexisting, ReusesDescriptorNumberForAnotherFile) {
  std::optional<FileDescriptor> &held = Preexisting();
  if (!held.has_value()) {
    ADD_FAILURE() << "preexisting descriptor missing";
    return;
  }
  std::string path_b = absl::StrCat(TempDir(), "/fd_census_preexisting_b");
  // Closing first frees the lowest fd number so the next open takes it.
  CHECK_OK(held->Close());
  held.reset();
  absl::StatusOr<FileDescriptor> replacement = BackingOpenat(
      DirFd::kCwd, path_b, O_CREAT | O_RDWR | O_TRUNC, kProbeFileMode);
  CHECK_OK(replacement);
  std::move(*replacement).Leak();
}

TEST_F(SuiteWithPreexisting, ReusesDescriptorNumberForSamePathNewInode) {
  std::optional<FileDescriptor> &held = Preexisting();
  if (!held.has_value()) {
    ADD_FAILURE() << "preexisting descriptor missing";
    return;
  }
  std::string path_a = absl::StrCat(TempDir(), "/fd_census_preexisting_a");
  CHECK_OK(syscalls::unlink(path_a));
  CHECK_OK(held->Close());
  held.reset();
  absl::StatusOr<FileDescriptor> replacement = BackingOpenat(
      DirFd::kCwd, path_a, O_CREAT | O_RDWR | O_TRUNC, kProbeFileMode);
  CHECK_OK(replacement);
  std::move(*replacement).Leak();
}

// Holds an eventfd in SetUpTestSuite; the test replaces it with an epoll fd
// (same anon_inode dev/ino, different symlink target).
class SuiteWithAnonInode : public ::testing::Test {
 protected:
  static void SetUpTestSuite() {
    absl::StatusOr<FileDescriptor> fd = syscalls::eventfd(0);
    CHECK_OK(fd);
    Preexisting() = std::move(*fd);
  }

  static void TearDownTestSuite() { Preexisting().reset(); }

  static std::optional<FileDescriptor> &Preexisting() {
    static absl::NoDestructor<std::optional<FileDescriptor>> held;
    return *held;
  }
};

TEST_F(SuiteWithAnonInode, ReusesDescriptorNumberForDifferentAnonInode) {
  std::optional<FileDescriptor> &held = Preexisting();
  if (!held.has_value()) {
    ADD_FAILURE() << "preexisting eventfd missing";
    return;
  }
  CHECK_OK(held->Close());
  held.reset();
  absl::StatusOr<FileDescriptor> epoll = EpollCreate1();
  CHECK_OK(epoll);
  std::move(*epoll).Leak();
}

// Opens a descriptor in SetUpTestSuite and closes it in TearDownTestSuite.
class SuiteKeepsDescriptor : public ::testing::Test {
 protected:
  static void SetUpTestSuite() {
    absl::StatusOr<FileDescriptor> fd = syscalls::open("/dev/null", O_RDONLY);
    CHECK_OK(fd);
    Held() = std::move(*fd);
  }

  static void TearDownTestSuite() { Held().reset(); }

  static std::optional<FileDescriptor> &Held() {
    static absl::NoDestructor<std::optional<FileDescriptor>> held;
    return *held;
  }
};

TEST_F(SuiteKeepsDescriptor, FirstTest) { EXPECT_TRUE(Held().has_value()); }

TEST_F(SuiteKeepsDescriptor, SecondTest) { EXPECT_TRUE(Held().has_value()); }

// Opens a descriptor in SetUpTestSuite and forgets to close it.
class SuiteLeaksDescriptor : public ::testing::Test {
 protected:
  static void SetUpTestSuite() {
    FileDescriptor fd = OpenLeakedFileForStackTest();
    std::move(fd).Leak();
  }
};

TEST_F(SuiteLeaksDescriptor, Body) { SUCCEED(); }

// Runs a background thread that repeatedly opens and closes descriptors while
// tests start and end, then joins it in TearDownTestSuite.
class ConcurrentSuite : public ::testing::Test {
 protected:
  struct State {
    std::atomic<bool> stop{false};
    absl::Notification started;
    std::optional<std::thread> worker;
  };

  static State &Shared() {
    static absl::NoDestructor<State> state;
    return *state;
  }

  static void SetUpTestSuite() {
    State &state = Shared();
    state.stop.store(false, std::memory_order_relaxed);
    state.worker.emplace([&state] {
      state.started.Notify();
      while (!state.stop.load(std::memory_order_relaxed)) {
        absl::StatusOr<FileDescriptor> fd =
            syscalls::open("/dev/null", O_RDONLY);
        CHECK_OK(fd);
      }
    });
    state.started.WaitForNotification();
  }

  static void TearDownTestSuite() {
    State &state = Shared();
    state.stop.store(true, std::memory_order_relaxed);
    if (state.worker.has_value()) {
      state.worker->join();
      state.worker.reset();
    }
  }
};

TEST_F(ConcurrentSuite, ChurnsDescriptorsDuringCensus) { SUCCEED(); }

}  // namespace
}  // namespace bedrock
