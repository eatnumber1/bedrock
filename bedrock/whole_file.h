// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Files read and written whole, and directories, over the Backing wrappers: for
// the programs of a build, and for tests (testonly/files.h).
#ifndef BEDROCK_WHOLE_FILE_H_
#define BEDROCK_WHOLE_FILE_H_

#include <fcntl.h>
#include <sys/types.h>

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/dirents.h"
#include "bedrock/fd.h"

namespace bedrock {

// Everything `fd` yields from its offset to the end of the file, or to the
// peer's close for a socket. Not `ReadAll`: bedrock::ReadAll
// (bedrock/subprocess.h) takes the same argument.
inline absl::StatusOr<std::string> ReadAllFromBacking(
    const FileDescriptor &fd) {
  // chosen: 4 KiB, one page on x86-64; the contents read do not depend on it.
  constexpr size_t kChunkBytes = 4096;
  std::string contents;
  char buf[kChunkBytes];
  while (true) {
    ASSIGN_OR_RETURN(size_t n, BackingRead(fd, buf, sizeof(buf)));
    if (n == 0) return contents;
    contents.append(buf, n);
  }
}

// The whole contents of the file at `path`, read through the syscalls::
// wrappers, as fits a small file or one of
// /proc.
inline absl::StatusOr<std::string> ReadFileToString(std::string_view path) {
  ASSIGN_OR_RETURN(FileDescriptor fd,
                   BackingOpenat(DirFd::kCwd, path, O_RDONLY));
  return ReadAllFromBacking(fd);
}

// The names in the directory at `path` (without "." and ".."), sorted, read
// with getdents64.
inline absl::StatusOr<std::vector<std::string>> ListDirectory(
    std::string_view path) {
  ASSIGN_OR_RETURN(FileDescriptor dir,
                   BackingOpenat(DirFd::kCwd, path, O_RDONLY | O_DIRECTORY));
  std::vector<std::string> names;
  // chosen: 32 KiB, room for many entries per getdents64 call; the loop reads
  // to the end, so any size lists the same names.
  constexpr size_t kBufferBytes = 32768;
  std::vector<char> buf(kBufferBytes);
  while (true) {
    ASSIGN_OR_RETURN(ssize_t n, BackingGetdents64(dir, buf.data(), buf.size()));
    if (n == 0) break;
    RETURN_IF_ERROR(ForEachDirentName(
        std::span<const char>(buf).first(static_cast<size_t>(n)),
        [&](std::string_view name) { names.emplace_back(name); }));
  }
  absl::c_sort(names);
  return names;
}

// A new directory at `path` (mode 0700).
inline absl::Status MakeDirectory(std::string_view path) {
  constexpr mode_t kMode = 0700;
  return BackingMkdirat(DirFd::kCwd, path, kMode);
}

// The size in bytes of the file at `path`.
inline absl::StatusOr<off_t> FileSize(std::string_view path) {
  ASSIGN_OR_RETURN(struct stat st, BackingFstatat(DirFd::kCwd, path));
  return st.st_size;
}

// Replaces the file at `path` with `text`: created 0644 if missing,
// truncated, then written whole (a short write is retried from where it
// stopped).
inline absl::Status WriteStringToFile(std::string_view path,
                                      std::string_view text) {
  // chosen: rw-r--r--, which others may read.
  constexpr mode_t kMode = 0644;
  ASSIGN_OR_RETURN(
      FileDescriptor fd,
      BackingOpenat(DirFd::kCwd, path, O_WRONLY | O_CREAT | O_TRUNC, kMode));
  while (!text.empty()) {
    ASSIGN_OR_RETURN(size_t n, BackingWrite(fd, text.data(), text.size()));
    text.remove_prefix(n);
  }
  return absl::OkStatus();
}

}  // namespace bedrock

#endif  // BEDROCK_WHOLE_FILE_H_
