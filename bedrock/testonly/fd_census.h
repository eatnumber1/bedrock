// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// File descriptor leak census for gtest binaries: compares /proc/self/fd
// before and after each test (after SetUpTestSuite), compares suite start/end
// for suite-level leaks, and flags inherited descriptors beyond 0, 1 and 2 in
// child processes. Under the address sanitizer, failure reports include the
// open stack recorded at FdAccess::Wrap.
#ifndef BEDROCK_TESTONLY_FD_CENSUS_H_
#define BEDROCK_TESTONLY_FD_CENSUS_H_

#include <sys/types.h>

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/functional/any_invocable.h"
#include "absl/functional/function_ref.h"
#include "absl/status/statusor.h"
#include "bedrock/fd.h"
#include "gtest/gtest.h"

namespace bedrock {

// One open descriptor as /proc/<pid>/fd reports it: its number, the device and
// inode of the underlying open file (via stat following the procfs magic link),
// and the text of the procfs symlink. Comparing all three catches descriptor
// number reuse across both different inodes at the same path and different
// anon_inode types that share one inode.
struct FdEntry {
  int fd = -1;
  dev_t dev = 0;
  ino_t ino = 0;
  std::string target;
  bool has_stat = false;

  bool SameOpenFile(const FdEntry &other) const {
    return has_stat == other.has_stat && dev == other.dev && ino == other.ino &&
           target == other.target;
  }
  bool operator==(const FdEntry &) const = default;
};

// Open descriptors observed at one instant, keyed and ordered by fd number.
using FdSnapshot = absl::btree_map<int, FdEntry>;

// Environment-derived hints for recognizing descriptors opened lazily by test
// infrastructure (LLVM coverage profile, sanitizer log files).
struct RuntimeDescriptorContext {
  std::string llvm_profile_file;
  std::vector<std::string> sanitizer_log_prefixes;
};

// Reads LLVM_PROFILE_FILE and *_OPTIONS log_path=... from the environment.
RuntimeDescriptorContext ReadRuntimeDescriptorContext();

// Whether `entry` is a descriptor that runtime infrastructure (coverage or a
// sanitizer) opens once and keeps, judged by what it points to.
bool IsKnownRuntimeDescriptor(const FdEntry &entry,
                              const RuntimeDescriptorContext &context);

// Whether the task whose /proc/.../stat file is open on `stat_fd` is still
// live (not already released and lacking PF_EXITING). Returns false if
// reading returns ESRCH (fs/proc/base.c:proc_single_show, Linux v7.3-rc7:
// the task was released after the file was opened).
absl::StatusOr<bool> IsTaskStatLive(const FileDescriptor &stat_fd);

// Whether this process currently has any other live thread (a task in
// <proc_root>/self/task other than the calling thread whose kernel flags lack
// PF_EXITING). Returns std::nullopt when procfs is unavailable.
absl::StatusOr<std::optional<bool>> HasLiveOtherThread(
    std::string_view proc_root = "/proc");

// Reads open descriptors from an already-open /proc/<pid>/fd directory
// descriptor, optionally omitting `excluded_fd`. Returns std::nullopt if the
// target process is released before or during getdents64
// (fs/proc/fd.c:proc_readfd_common, Linux v7.3-rc7: ENOENT).
absl::StatusOr<std::optional<FdSnapshot>> TakeFdSnapshotFromDir(
    const FileDescriptor &dir, std::optional<int> excluded_fd = std::nullopt);

// Reads <proc_root>/self/fd, omitting the directory descriptor opened for the
// scan itself by its exact number. Returns std::nullopt when procfs is
// unavailable (ENOENT, ENOTDIR, EACCES, EPERM).
absl::StatusOr<std::optional<FdSnapshot>> TakeSelfFdSnapshot(
    std::string_view proc_root = "/proc");

// Reads the /proc/<pid>/fd directory at `path` relative to `base`. Returns
// std::nullopt when procfs is unavailable or the target process is released
// before or during the scan.
absl::StatusOr<std::optional<FdSnapshot>> TakeProcessFdSnapshotAt(
    DirFd base, std::string_view path);

// Reads <proc_root>/<pid>/fd for process `pid`. Returns std::nullopt when
// procfs is unavailable or process `pid` is released before or during the scan.
absl::StatusOr<std::optional<FdSnapshot>> TakeProcessFdSnapshot(
    pid_t pid, std::string_view proc_root = "/proc");

// Descriptors in `after` not present with the same (dev, ino, target) in
// `before`, excluding known runtime descriptors and any descriptor `is_allowed`
// accepts. Closing a descriptor present in `before` is not a leak.
std::vector<FdEntry> FindLeakedDescriptors(
    const FdSnapshot &before, const FdSnapshot &after,
    const RuntimeDescriptorContext &context,
    absl::FunctionRef<bool(const FdEntry &)> is_allowed = [](const FdEntry &) {
      return false;
    });

// Descriptors in a child process above STDERR_FILENO (2), excluding known
// runtime descriptors and any descriptor `is_allowed` accepts.
std::vector<FdEntry> FindExtraChildDescriptors(
    const FdSnapshot &child, const RuntimeDescriptorContext &context,
    absl::FunctionRef<bool(const FdEntry &)> is_allowed = [](const FdEntry &) {
      return false;
    });

// Checks the calling process for inherited descriptors above 2. Returns empty
// if procfs is unavailable.
absl::StatusOr<std::vector<FdEntry>> CheckSelfChildDescriptors(
    std::string_view proc_root = "/proc");

// Checks child process `pid` for open descriptors above 2. Returns empty if
// procfs is unavailable.
absl::StatusOr<std::vector<FdEntry>> CheckChildDescriptors(
    pid_t pid, std::string_view proc_root = "/proc");

// Formats a failure message listing each descriptor's number, target, dev/ino,
// and (under the address sanitizer, when `include_open_stacks` is true) the
// open stack recorded at FdAccess::Wrap.
std::string FormatDescriptorReport(std::string_view heading,
                                   std::span<const FdEntry> entries,
                                   bool include_open_stacks = true);

// Options for FdCensusListener.
struct FdCensusOptions {
  // Root of procfs; defaults to "/proc".
  std::string proc_root = "/proc";
  // If true, OnTestProgramStart fails the run if any descriptor above 2
  // (excluding known runtime descriptors) was inherited.
  bool check_inherited_fds = true;
  // Optional project-specific allowlist predicate for descriptors that are
  // known to stay open for the lifetime of the process.
  absl::AnyInvocable<bool(const FdEntry &) const> is_allowed = nullptr;
};

// gtest listener that fails tests and suites that leak descriptors, and
// programs that inherit descriptors above 2. Skips a snapshot whenever procfs
// is unavailable or another live thread exists, so the verdict never depends
// on timing, and reports the count of skipped tests at program end if nonzero.
class FdCensusListener : public ::testing::EmptyTestEventListener {
 public:
  explicit FdCensusListener(FdCensusOptions options = {});

  void OnTestProgramStart(const ::testing::UnitTest &unit_test) override;
  void OnTestSuiteStart(const ::testing::TestSuite &test_suite) override;
  void OnTestStart(const ::testing::TestInfo &test_info) override;
  void OnTestEnd(const ::testing::TestInfo &test_info) override;
  void OnTestSuiteEnd(const ::testing::TestSuite &test_suite) override;
  void OnTestProgramEnd(const ::testing::UnitTest &unit_test) override;

 private:
  enum class SkipReason { kNone, kLiveThread, kNoProc, kError };

  struct SnapshotResult {
    std::optional<FdSnapshot> snapshot = std::nullopt;
    SkipReason skip = SkipReason::kNone;
  };

  bool IsAllowed(const FdEntry &entry) const;
  SnapshotResult SnapshotIfQuiet() const;
  void RecordTestSkip(SkipReason reason);

  FdCensusOptions options_;
  RuntimeDescriptorContext runtime_context_;
  std::optional<FdSnapshot> suite_before_;
  std::optional<FdSnapshot> test_before_;
  SkipReason test_start_skip_ = SkipReason::kNone;
  int skipped_live_thread_ = 0;
  int skipped_no_proc_ = 0;
  // Descriptors already reported as leaked by a test in the current suite, so
  // OnTestSuiteEnd does not report them a second time.
  absl::btree_set<int> suite_reported_fds_;
};

// Appends a new FdCensusListener to gtest's global listener list and returns
// it (gtest owns the pointer).
const ::testing::TestEventListener *absl_nonnull InstallFdCensusListener(
    FdCensusOptions options = {});

}  // namespace bedrock

// Code in namespace dcfs writes these names unqualified.
namespace dcfs {
// NOLINTNEXTLINE(google-build-using-namespace): they moved out of dcfs.
using namespace bedrock;
}  // namespace dcfs

#endif  // BEDROCK_TESTONLY_FD_CENSUS_H_
