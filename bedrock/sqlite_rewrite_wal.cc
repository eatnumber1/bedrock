// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/sqlite_rewrite_wal.h"

#include <fcntl.h>
#include <sys/types.h>

#include <array>
#include <cerrno>
#include <cstddef>
#include <string>
#include <string_view>

#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/fd.h"
#include "bedrock/sqlite_files_at.h"
#include "bedrock/status.h"

namespace bedrock {

absl::Status RewriteWal(std::string_view database) {
  // chosen: whole pages, few calls, and little of a stack.
  constexpr size_t kPart = size_t{1} << 16;
  std::string log = absl::StrCat(database, "-wal");
  SqliteFilesAt::Place place = SqliteFilesAt::PlaceOf(log);
  absl::StatusOr<FileDescriptor> file =
      BackingOpenat(place.dir, place.name, O_RDWR | O_NOFOLLOW);
  if (!file.ok()) return OkIfErrno(file.status(), ENOENT);
  std::array<char, kPart> bytes = {};
  for (off_t offset = 0;;) {
    ASSIGN_OR_RETURN(size_t count,
                     BackingPread(*file, bytes.data(), bytes.size(), offset));
    if (count == 0) return BackingFsync(*file);
    // What a short write left is read again.
    ASSIGN_OR_RETURN(size_t written,
                     BackingPwrite(*file, bytes.data(), count, offset));
    offset += static_cast<off_t>(written);
  }
}

}  // namespace bedrock
