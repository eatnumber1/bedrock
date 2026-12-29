// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/testonly/fd_census.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/nullability.h"
#include "absl/functional/function_ref.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/dirents.h"
#include "bedrock/fd.h"
#include "bedrock/proc_file.h"
#include "bedrock/status.h"
#include "bedrock/syscalls.h"
#include "bedrock/syscalls_environment.h"
#include "bedrock/whole_file.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

// Buffer size for getdents64 on /proc/<pid>/fd; loop reads to EOF regardless.
constexpr size_t kDirentBufferBytes = 32768;
// Initial and maximum sizes for growing readlinkat buffer on procfs links.
constexpr size_t kInitialLinkBytes = 4096;
constexpr size_t kMaxLinkBytes = 65536;
// Highest descriptor number a child process may inherit without O_CLOEXEC.
constexpr int kLastStandardFd = STDERR_FILENO;
// PF_EXITING (include/linux/sched.h): set on entry to do_exit(), before
// exit_mm() wakes pthread_join(), after which the task never returns to user
// space or opens/closes descriptors in the shared files_struct.
constexpr uint64_t kPfExiting = 0x00000004;
// proc_pid_stat(5) field indices after the closing ')' of field 2 (comm):
// field 3 is index 0, field 9 (flags) is index 6, field 20 (num_threads) is 17.
constexpr size_t kStatFlagsIndex = 9 - 3;
constexpr size_t kStatNumThreadsIndex = 20 - 3;

bool IsProcUnavailable(const absl::Status &status) {
  int err = StatusToErrno(status);
  return err == ENOENT || err == ENOTDIR || err == EACCES || err == EPERM;
}

absl::StatusOr<int> DescriptorNumberViaProc(const FileDescriptor &fd) {
  std::string path = ProcFdPath(fd);
  std::string_view suffix = path;
  if (!absl::ConsumePrefix(&suffix, "/proc/self/fd/")) {
    return InternalErrorBuilder() << "unexpected ProcFdPath: " << path;
  }
  int number = -1;
  if (!absl::SimpleAtoi(suffix, &number) || number < 0) {
    return InternalErrorBuilder() << "non-numeric ProcFdPath: " << path;
  }
  return number;
}

absl::StatusOr<std::optional<std::string>> ReadLinkAtOrGone(
    const FileDescriptor &dir, std::string_view name) {
  std::string buf(kInitialLinkBytes, '\0');
  while (true) {
    absl::StatusOr<size_t> n =
        BackingReadlinkat(dir, name, buf.data(), buf.size());
    if (!n.ok()) {
      if (StatusToErrno(n.status()) == ENOENT) return std::nullopt;
      return n.status();
    }
    if (*n < buf.size() || buf.size() >= kMaxLinkBytes) {
      buf.resize(*n);
      return buf;
    }
    buf.resize(buf.size() * 2);
  }
}

absl::StatusOr<std::optional<struct stat>> StatOrGone(
    const FileDescriptor &dir, std::string_view name, bool &has_stat) {
  absl::StatusOr<struct stat> st = BackingFstatat(dir, name, 0);
  if (st.ok()) {
    has_stat = true;
    return *st;
  }
  if (StatusToErrno(st.status()) == ENOENT) return std::nullopt;
  has_stat = false;
  struct stat empty = {};
  return empty;
}

// Reads one descriptor's target and (dev, ino), skipping descriptors closed
// concurrently (ENOENT) and re-reading once if (dev, ino) changed across the
// readlinkat call.
absl::StatusOr<std::optional<FdEntry>> ReadSingleFdEntry(
    const FileDescriptor &dir, int fd, std::string_view name) {
  bool has_st1 = false;
  ASSIGN_OR_RETURN(std::optional<struct stat> st1,
                   StatOrGone(dir, name, has_st1));
  if (!st1.has_value()) return std::nullopt;
  ASSIGN_OR_RETURN(std::optional<std::string> target,
                   ReadLinkAtOrGone(dir, name));
  if (!target.has_value()) return std::nullopt;
  bool has_st2 = false;
  ASSIGN_OR_RETURN(std::optional<struct stat> st2,
                   StatOrGone(dir, name, has_st2));
  if (!st2.has_value()) return std::nullopt;
  if (has_st1 && has_st2 &&
      (st1->st_dev != st2->st_dev || st1->st_ino != st2->st_ino)) {
    ASSIGN_OR_RETURN(target, ReadLinkAtOrGone(dir, name));
    if (!target.has_value()) return std::nullopt;
  }
  FdEntry entry = {.fd = fd, .target = std::move(*target), .has_stat = has_st2};
  if (has_st2) {
    entry.dev = st2->st_dev;
    entry.ino = st2->st_ino;
  }
  return entry;
}

absl::StatusOr<std::optional<std::vector<std::string>>> ReadDirentNamesOrGone(
    const FileDescriptor &dir) {
  std::vector<std::string> names;
  std::vector<char> buf(kDirentBufferBytes);
  while (true) {
    absl::StatusOr<ssize_t> got =
        BackingGetdents64(dir, buf.data(), buf.size());
    if (!got.ok()) {
      // proc_readfd_common (fs/proc/fd.c, Linux v7.3-rc7) returns ENOENT if the
      // process is released after /proc/<pid>/fd was opened.
      if (StatusToErrno(got.status()) == ENOENT) return std::nullopt;
      return got.status();
    }
    ssize_t n = *got;
    if (n == 0) return names;
    RETURN_IF_ERROR(ForEachDirentName(
        std::span<const char>(buf).first(static_cast<size_t>(n)),
        [&](std::string_view name) { names.emplace_back(name); }));
  }
}

absl::StatusOr<std::optional<FdSnapshot>> TakeSnapshotOfDir(
    DirFd base, std::string_view fd_dir_path, bool exclude_self_dir_fd) {
  absl::StatusOr<FileDescriptor> dir =
      BackingOpenat(base, fd_dir_path, O_RDONLY | O_DIRECTORY);
  if (!dir.ok()) {
    // proc_pid_permission (fs/proc/base.c, Linux v7.3-rc7) returns ESRCH if the
    // process is released between /proc/<pid> lookup and permission check.
    if (IsProcUnavailable(dir.status()) ||
        StatusToErrno(dir.status()) == ESRCH) {
      return std::nullopt;
    }
    return dir.status();
  }
  std::optional<int> excluded_fd;
  if (exclude_self_dir_fd) {
    ASSIGN_OR_RETURN(excluded_fd, DescriptorNumberViaProc(*dir));
  }
  return TakeFdSnapshotFromDir(*dir, excluded_fd);
}

absl::StatusOr<uint64_t> ParseStatField(std::string_view stat, size_t index) {
  size_t name_end = stat.rfind(')');
  if (name_end != std::string_view::npos) {
    std::vector<std::string_view> fields =
        absl::StrSplit(stat.substr(name_end + 1), ' ', absl::SkipEmpty());
    uint64_t value = 0;
    if (fields.size() > index && absl::SimpleAtoi(fields[index], &value)) {
      return value;
    }
  }
  return InvalidArgumentErrorBuilder() << "not a /proc stat file: " << stat;
}

absl::StatusOr<bool> IsSiblingTaskLive(std::string_view task_dir,
                                       std::string_view tid_str,
                                       pid_t self_tid) {
  pid_t tid = 0;
  if (!absl::SimpleAtoi(tid_str, &tid) || tid == self_tid) return false;
  absl::StatusOr<FileDescriptor> stat_fd =
      syscalls::open(absl::StrCat(task_dir, "/", tid_str, "/stat"), O_RDONLY);
  if (!stat_fd.ok()) {
    // proc_task_lookup / proc_pident_lookup (fs/proc/base.c, Linux v7.3-rc7)
    // return ENOENT if the thread is released between listing and open.
    if (StatusToErrno(stat_fd.status()) == ENOENT) return false;
    return stat_fd.status();
  }
  return IsTaskStatLive(*stat_fd);
}

void ExtractSanitizerLogPaths(std::string_view options,
                              std::vector<std::string> &prefixes) {
  for (std::string_view token :
       absl::StrSplit(options, absl::ByAnyChar(": \t"), absl::SkipEmpty())) {
    if (absl::ConsumePrefix(&token, "log_path=") && !token.empty() &&
        token != "stdout" && token != "stderr") {
      prefixes.emplace_back(token);
    }
  }
}

bool MatchesProfilePattern(std::string_view path, std::string_view pattern) {
  if (pattern.empty()) return false;
  size_t pct = pattern.find('%');
  if (pct == std::string_view::npos) return path == pattern;
  std::string_view prefix = pattern.substr(0, pct);
  return !prefix.empty() && absl::StartsWith(path, prefix);
}

}  // namespace

RuntimeDescriptorContext ReadRuntimeDescriptorContext() {
  RuntimeDescriptorContext ctx;
  if (std::optional<std::string> prof = syscalls::getenv("LLVM_PROFILE_FILE");
      prof.has_value()) {
    ctx.llvm_profile_file = std::move(*prof);
  }
  constexpr std::array<std::string_view, 5> kSanitizerVars = {
      "ASAN_OPTIONS", "TSAN_OPTIONS", "MSAN_OPTIONS", "UBSAN_OPTIONS",
      "LSAN_OPTIONS"};
  for (std::string_view var : kSanitizerVars) {
    if (std::optional<std::string> val = syscalls::getenv(var);
        val.has_value()) {
      ExtractSanitizerLogPaths(*val, ctx.sanitizer_log_prefixes);
    }
  }
  return ctx;
}

bool IsKnownRuntimeDescriptor(const FdEntry &entry,
                              const RuntimeDescriptorContext &context) {
  std::string_view path = absl::StripSuffix(entry.target, " (deleted)");
  if (absl::EndsWith(path, ".profraw") || absl::EndsWith(path, ".profdata") ||
      absl::EndsWith(path, ".gcda")) {
    return true;
  }
  if (MatchesProfilePattern(path, context.llvm_profile_file)) return true;
  return absl::c_any_of(
      context.sanitizer_log_prefixes, [&](const std::string &prefix) {
        return path == prefix ||
               absl::StartsWith(path, absl::StrCat(prefix, "."));
      });
}

absl::StatusOr<bool> IsTaskStatLive(const FileDescriptor &stat_fd) {
  absl::StatusOr<std::string> stat = ReadProcFile(stat_fd);
  if (!stat.ok()) {
    // proc_single_show (fs/proc/base.c, Linux v7.3-rc7) returns ESRCH if the
    // task is released after its stat file was opened.
    if (StatusToErrno(stat.status()) == ESRCH) return false;
    return stat.status();
  }
  ASSIGN_OR_RETURN(uint64_t flags, ParseStatField(*stat, kStatFlagsIndex));
  return (flags & kPfExiting) == 0;
}

absl::StatusOr<std::optional<bool>> HasLiveOtherThread(
    std::string_view proc_root) {
  absl::StatusOr<std::string> self_stat =
      ReadProcFile(absl::StrCat(proc_root, "/self/stat"));
  if (!self_stat.ok()) {
    if (IsProcUnavailable(self_stat.status())) return std::nullopt;
    return self_stat.status();
  }
  ASSIGN_OR_RETURN(uint64_t num_threads,
                   ParseStatField(*self_stat, kStatNumThreadsIndex));
  if (num_threads <= 1) return false;
  std::string task_dir = absl::StrCat(proc_root, "/self/task");
  absl::StatusOr<std::vector<std::string>> tids = ListDirectory(task_dir);
  if (!tids.ok()) {
    if (IsProcUnavailable(tids.status())) return std::nullopt;
    return tids.status();
  }
  pid_t self_tid = syscalls::gettid();
  for (const std::string &tid_str : *tids) {
    ASSIGN_OR_RETURN(bool live, IsSiblingTaskLive(task_dir, tid_str, self_tid));
    if (live) return true;
  }
  return false;
}

absl::StatusOr<std::optional<FdSnapshot>> TakeFdSnapshotFromDir(
    const FileDescriptor &dir, std::optional<int> excluded_fd) {
  ASSIGN_OR_RETURN(std::optional<std::vector<std::string>> names,
                   ReadDirentNamesOrGone(dir));
  if (!names.has_value()) return std::nullopt;
  FdSnapshot snapshot;
  for (const std::string &name : *names) {
    int fd = -1;
    if (!absl::SimpleAtoi(name, &fd) || fd < 0) continue;
    if (excluded_fd.has_value() && fd == *excluded_fd) continue;
    ASSIGN_OR_RETURN(std::optional<FdEntry> entry,
                     ReadSingleFdEntry(dir, fd, name));
    if (entry.has_value()) snapshot.emplace(fd, std::move(*entry));
  }
  return snapshot;
}

absl::StatusOr<std::optional<FdSnapshot>> TakeSelfFdSnapshot(
    std::string_view proc_root) {
  return TakeSnapshotOfDir(DirFd::kCwd, absl::StrCat(proc_root, "/self/fd"),
                           /*exclude_self_dir_fd=*/true);
}

absl::StatusOr<std::optional<FdSnapshot>> TakeProcessFdSnapshotAt(
    DirFd base, std::string_view path) {
  return TakeSnapshotOfDir(base, path, /*exclude_self_dir_fd=*/false);
}

absl::StatusOr<std::optional<FdSnapshot>> TakeProcessFdSnapshot(
    pid_t pid, std::string_view proc_root) {
  return TakeProcessFdSnapshotAt(DirFd::kCwd,
                                 absl::StrCat(proc_root, "/", pid, "/fd"));
}

std::vector<FdEntry> FindLeakedDescriptors(
    const FdSnapshot &before, const FdSnapshot &after,
    const RuntimeDescriptorContext &context,
    absl::FunctionRef<bool(const FdEntry &)> is_allowed) {
  std::vector<FdEntry> leaked;
  for (const auto &[fd, entry] : after) {
    auto it = before.find(fd);
    if (it != before.end() && it->second.SameOpenFile(entry)) continue;
    if (IsKnownRuntimeDescriptor(entry, context) || is_allowed(entry)) continue;
    leaked.push_back(entry);
  }
  return leaked;
}

std::vector<FdEntry> FindExtraChildDescriptors(
    const FdSnapshot &child, const RuntimeDescriptorContext &context,
    absl::FunctionRef<bool(const FdEntry &)> is_allowed) {
  std::vector<FdEntry> extra;
  for (const auto &[fd, entry] : child) {
    if (fd <= kLastStandardFd) continue;
    if (IsKnownRuntimeDescriptor(entry, context) || is_allowed(entry)) continue;
    extra.push_back(entry);
  }
  return extra;
}

absl::StatusOr<std::vector<FdEntry>> CheckSelfChildDescriptors(
    std::string_view proc_root) {
  ASSIGN_OR_RETURN(std::optional<FdSnapshot> snap,
                   TakeSelfFdSnapshot(proc_root));
  if (!snap.has_value()) return std::vector<FdEntry>{};
  return FindExtraChildDescriptors(*snap, ReadRuntimeDescriptorContext());
}

absl::StatusOr<std::vector<FdEntry>> CheckChildDescriptors(
    pid_t pid, std::string_view proc_root) {
  ASSIGN_OR_RETURN(std::optional<FdSnapshot> snap,
                   TakeProcessFdSnapshot(pid, proc_root));
  if (!snap.has_value()) return std::vector<FdEntry>{};
  return FindExtraChildDescriptors(*snap, ReadRuntimeDescriptorContext());
}

std::string FormatDescriptorReport(std::string_view heading,
                                   std::span<const FdEntry> entries,
                                   bool include_open_stacks) {
  std::string out = absl::StrCat(heading, ":\n");
  for (const FdEntry &entry : entries) {
    absl::StrAppendFormat(&out, "  fd %d -> %s (dev=%u, ino=%u)\n", entry.fd,
                          entry.target, static_cast<uint64_t>(entry.dev),
                          static_cast<uint64_t>(entry.ino));
    if (include_open_stacks) {
      std::string stack = FormatDescriptorOpenStack(entry.fd);
      if (!stack.empty()) {
        absl::StrAppend(&out, "  opened at:\n", stack);
      }
    }
  }
  return out;
}

FdCensusListener::FdCensusListener(FdCensusOptions options)
    : options_(std::move(options)),
      runtime_context_(ReadRuntimeDescriptorContext()) {}

void FdCensusListener::OnTestProgramStart(
    const ::testing::UnitTest & /*unit_test*/) {
  if (!options_.check_inherited_fds) return;
  SnapshotResult snap = SnapshotIfQuiet();
  if (!snap.snapshot.has_value()) return;
  std::vector<FdEntry> extras = FindExtraChildDescriptors(
      *snap.snapshot, runtime_context_,
      [this](const FdEntry &entry) { return IsAllowed(entry); });
  if (!extras.empty()) {
    ADD_FAILURE() << FormatDescriptorReport(
        "process inherited file descriptor(s) above 2 (missing O_CLOEXEC?)",
        extras, /*include_open_stacks=*/false);
  }
}

void FdCensusListener::OnTestSuiteStart(
    const ::testing::TestSuite & /*test_suite*/) {
  suite_reported_fds_.clear();
  suite_before_ = std::move(SnapshotIfQuiet().snapshot);
}

void FdCensusListener::OnTestStart(const ::testing::TestInfo & /*test_info*/) {
  SnapshotResult before = SnapshotIfQuiet();
  test_before_ = std::move(before.snapshot);
  test_start_skip_ = before.skip;
}

void FdCensusListener::OnTestEnd(const ::testing::TestInfo &test_info) {
  std::optional<FdSnapshot> before = std::move(test_before_);
  SkipReason start_skip = test_start_skip_;
  test_before_.reset();
  test_start_skip_ = SkipReason::kNone;
  if (!before.has_value()) {
    RecordTestSkip(start_skip);
    return;
  }
  SnapshotResult after = SnapshotIfQuiet();
  if (!after.snapshot.has_value()) {
    RecordTestSkip(after.skip);
    return;
  }
  std::vector<FdEntry> leaked = FindLeakedDescriptors(
      *before, *after.snapshot, runtime_context_,
      [this](const FdEntry &entry) { return IsAllowed(entry); });
  if (leaked.empty()) return;
  for (const FdEntry &entry : leaked) suite_reported_fds_.insert(entry.fd);
  ADD_FAILURE() << FormatDescriptorReport(
      absl::StrCat("test ", test_info.test_suite_name(), ".", test_info.name(),
                   " leaked file descriptor(s)"),
      leaked, /*include_open_stacks=*/true);
}

void FdCensusListener::OnTestSuiteEnd(const ::testing::TestSuite &test_suite) {
  std::optional<FdSnapshot> before = std::move(suite_before_);
  suite_before_.reset();
  if (!before.has_value()) return;
  SnapshotResult after = SnapshotIfQuiet();
  if (!after.snapshot.has_value()) return;
  std::vector<FdEntry> leaked = FindLeakedDescriptors(
      *before, *after.snapshot, runtime_context_, [this](const FdEntry &entry) {
        return IsAllowed(entry) || suite_reported_fds_.contains(entry.fd);
      });
  if (leaked.empty()) return;
  ADD_FAILURE() << FormatDescriptorReport(
      absl::StrCat("test suite ", test_suite.name(),
                   " leaked file descriptor(s)"),
      leaked, /*include_open_stacks=*/true);
}

void FdCensusListener::OnTestProgramEnd(
    const ::testing::UnitTest & /*unit_test*/) {
  if (skipped_live_thread_ == 0 && skipped_no_proc_ == 0) return;
  absl::FPrintF(
      stderr,
      "fd_census: skipped tests: %d (live sibling thread), %d (no /proc)\n",
      skipped_live_thread_, skipped_no_proc_);
}

bool FdCensusListener::IsAllowed(const FdEntry &entry) const {
  return options_.is_allowed != nullptr && options_.is_allowed(entry);
}

FdCensusListener::SnapshotResult FdCensusListener::SnapshotIfQuiet() const {
  absl::StatusOr<std::optional<bool>> has_other =
      HasLiveOtherThread(options_.proc_root);
  if (!has_other.ok()) {
    ADD_FAILURE() << "fd_census: failed to inspect threads: "
                  << has_other.status();
    return {.skip = SkipReason::kError};
  }
  if (!has_other->has_value()) return {.skip = SkipReason::kNoProc};
  if (**has_other) return {.skip = SkipReason::kLiveThread};
  absl::StatusOr<std::optional<FdSnapshot>> snap =
      TakeSelfFdSnapshot(options_.proc_root);
  if (!snap.ok()) {
    ADD_FAILURE() << "fd_census: failed to inspect descriptors: "
                  << snap.status();
    return {.skip = SkipReason::kError};
  }
  if (!snap->has_value()) return {.skip = SkipReason::kNoProc};
  return {.snapshot = std::move(**snap)};
}

void FdCensusListener::RecordTestSkip(SkipReason reason) {
  if (reason == SkipReason::kLiveThread) ++skipped_live_thread_;
  if (reason == SkipReason::kNoProc) ++skipped_no_proc_;
}

const ::testing::TestEventListener *absl_nonnull InstallFdCensusListener(
    FdCensusOptions options) {
  auto *listener = new FdCensusListener(std::move(options));
  ::testing::UnitTest::GetInstance()->listeners().Append(listener);
  return listener;
}

}  // namespace bedrock
