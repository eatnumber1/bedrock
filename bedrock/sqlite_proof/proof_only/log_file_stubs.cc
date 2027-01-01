// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Stand-ins for the calls that bedrock/sqlite_rewrite_wal.cc makes on the log:
// each may fail, and a read or a write may end at any byte but not before the
// first (mm/filemap.c:generic_perform_write, Linux v6.18, returns no 0 for a
// write of some bytes).
#include <sys/types.h>

#include <cerrno>
#include <cstddef>
#include <span>
#include <string_view>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/fd.h"
#include "bedrock/fd_raw.h"
#include "bedrock/proof/proved_test.h"
#include "bedrock/span_of.h"
#include "bedrock/sqlite_proof/log_file.h"
#include "bedrock/status.h"

namespace bedrock {
namespace {

// chosen: any number that no standard stream has.
constexpr int kLog = 7;

absl::Status Fails() {
  g_log_file.failed = true;
  return ErrnoToStatus(EIO, "");
}

}  // namespace

absl::StatusOr<FileDescriptor> BackingOpenat(DirFd, std::string_view, int,
                                             mode_t) {
  if (g_log_file.missing) return ErrnoToStatus(ENOENT, "");
  if (Either("the open fails")) return Fails();
  ++g_log_file.open;
  return FdAccess::Wrap(kLog);
}

// Neither this nor the next is optimized: clang makes a call that crux-llvm
// does not know (llvm.usub.sat) of how much is left behind an offset.
[[clang::optnone]] absl::StatusOr<size_t> BackingPread(const FileDescriptor &,
                                                       void *absl_nonnull buf,
                                                       size_t count,
                                                       off_t offset) {
  if (Either("the read fails")) return Fails();
  auto at = static_cast<size_t>(offset);
  std::span<char> to = SpanOf(static_cast<char *>(buf), count);
  size_t some = 0;
  while (some < count && at + some < g_log_file.size) {
    if (some != 0 && Either("the read ends here")) break;
    to[some] = g_log_file.bytes.at(at + some);
    ++some;
  }
  return some;
}

[[clang::optnone]] absl::StatusOr<size_t> BackingPwrite(
    const FileDescriptor &, const void *absl_nonnull buf, size_t count,
    off_t offset) {
  if (Either("the write fails")) return Fails();
  auto at = static_cast<size_t>(offset);
  g_log_file.synced = false;
  std::span<const char> from = SpanOf(static_cast<const char *>(buf), count);
  size_t some = 0;
  while (some < count) {
    if (some != 0 && Either("the write ends here")) break;
    if (at + some >= g_log_file.size ||
        from[some] != g_log_file.bytes.at(at + some)) {
      g_log_file.changed = true;
      break;
    }
    g_log_file.written.at(at + some) = true;
    ++some;
  }
  // A write that changed the file is wrong already, and ends the rewriting.
  if (g_log_file.changed) return Fails();
  return some;
}

absl::Status BackingFsync(const FileDescriptor &) {
  if (Either("the sync fails")) return Fails();
  g_log_file.synced = true;
  for (size_t i = 0; i < g_log_file.size; ++i) {
    if (!g_log_file.written.at(i)) {
      g_log_file.synced = false;
    }
  }
  return absl::OkStatus();
}

// The linker resolves the name.
// NOLINTNEXTLINE(misc-use-internal-linkage)
int CloseLog(int fd) __asm__("close");
int CloseLog(int fd) {
  if (fd == kLog) --g_log_file.open;
  return 0;
}

}  // namespace bedrock
