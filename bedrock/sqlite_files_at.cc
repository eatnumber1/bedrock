// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/sqlite_files_at.h"

#include <fcntl.h>
#include <sqlite3.h>
#include <sys/types.h>

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "absl/base/attributes.h"
#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/string_view.h"
#include "absl/strings/strip.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/fd.h"
#include "bedrock/fd_raw.h"
#include "bedrock/sqlite.h"
#include "bedrock/status.h"

namespace bedrock {
namespace {

// The unix VFS's calls this replaces, as its table names them, with the type
// of each (os_unix.c, aSyscall).
using OpenCall = int (*)(const char *absl_nonnull, int, int);
using AccessCall = int (*)(const char *absl_nonnull, int);
using StatCall = int (*)(const char *absl_nonnull, struct stat *absl_nonnull);
using UnlinkCall = int (*)(const char *absl_nonnull);
using OpenDirectoryCall = int (*)(const char *absl_nonnull, int *absl_nonnull);

// What Install holds while it is installed. Written by Install before any
// replaced call can run and read by them after; cleared by ~SqliteFilesAt,
// which puts SQLite's calls back first.
struct Held {
  FileDescriptor dir;
  std::string dir_path;
  // SQLite's own calls, for every other path, as its table holds them.
  sqlite3_syscall_ptr open = nullptr;
  sqlite3_syscall_ptr access = nullptr;
  sqlite3_syscall_ptr stat = nullptr;
  sqlite3_syscall_ptr lstat = nullptr;
  sqlite3_syscall_ptr unlink = nullptr;
  sqlite3_syscall_ptr open_directory = nullptr;
};
Held *g_held = nullptr;

// sqlite3_syscall_ptr is SQLite's generic function pointer type: its table
// holds each call as one, and os_unix.c casts it back to the call's type.
template <typename Call>
Call Own(sqlite3_syscall_ptr call ABSL_ATTRIBUTE_LIFETIME_BOUND) {
  return reinterpret_cast<Call>(call);
}

template <typename Call>
sqlite3_syscall_ptr Generic(Call call ABSL_ATTRIBUTE_LIFETIME_BOUND) {
  return reinterpret_cast<sqlite3_syscall_ptr>(call);
}

// The name of `path` in the held directory, if that is its directory: a
// path SQLite made by appending "/NAME" (or "-wal", "-shm" to such a path)
// to the directory's canonical path.
std::optional<std::string_view> NameInDir(std::string_view rest) {
  if (!absl::ConsumePrefix(&rest, g_held->dir_path)) return std::nullopt;
  if (g_held->dir_path != "/" && !absl::ConsumePrefix(&rest, "/")) {
    return std::nullopt;
  }
  if (rest.empty() || absl::StrContains(rest, '/')) return std::nullopt;
  return rest;
}

// -1 with errno set, as the call SQLite expects fails.
int Fail(const absl::Status &status) {
  errno = StatusToErrno(status);
  return -1;
}

int Open(const char *absl_nonnull path, int flags, int mode) {
  std::optional<std::string_view> name = NameInDir(path);
  if (!name.has_value()) return Own<OpenCall>(g_held->open)(path, flags, mode);
  absl::StatusOr<FileDescriptor> fd =
      BackingOpenat(g_held->dir, *name, flags, static_cast<mode_t>(mode));
  if (!fd.ok()) return Fail(fd.status());
  // SQLite owns and closes it (its "close" call).
  return FdAccess::Release(*std::move(fd));
}

int StatAt(const char *absl_nonnull path, struct stat *absl_nonnull buf,
           int flags, sqlite3_syscall_ptr own) {
  std::optional<std::string_view> name = NameInDir(path);
  if (!name.has_value()) return Own<StatCall>(own)(path, buf);
  absl::StatusOr<struct stat> st = BackingFstatat(g_held->dir, *name, flags);
  if (!st.ok()) return Fail(st.status());
  *buf = *st;
  return 0;
}

int Stat(const char *absl_nonnull path, struct stat *absl_nonnull buf) {
  return StatAt(path, buf, 0, g_held->stat);
}

int Lstat(const char *absl_nonnull path, struct stat *absl_nonnull buf) {
  return StatAt(path, buf, AT_SYMLINK_NOFOLLOW, g_held->lstat);
}

// SQLite asks access(2) whether a file exists (F_OK) or can be read and
// written (R_OK|W_OK, unixAccess's SQLITE_ACCESS_READWRITE). The program
// runs as root (Install), whom access(2) lets read and write any file that
// exists on a writable filesystem: a file that exists is the answer for both.
int Access(const char *absl_nonnull path, int mode) {
  std::optional<std::string_view> name = NameInDir(path);
  if (!name.has_value()) return Own<AccessCall>(g_held->access)(path, mode);
  absl::StatusOr<struct stat> st = BackingFstatat(g_held->dir, *name);
  if (!st.ok()) return Fail(st.status());
  return 0;
}

int Unlink(const char *absl_nonnull path) {
  std::optional<std::string_view> name = NameInDir(path);
  if (!name.has_value()) return Own<UnlinkCall>(g_held->unlink)(path);
  absl::Status removed = BackingUnlinkat(g_held->dir, *name, 0);
  if (!removed.ok()) return Fail(removed);
  return 0;
}

// SQLite's openDirectory: the directory of `path` (as os_unix.c cuts it at
// the last '/'), opened to fsync it; SQLITE_OK with its descriptor in
// `*fd`, or SQLITE_CANTOPEN.
int OpenDirectory(const char *absl_nonnull path, int *absl_nonnull fd) {
  std::string_view whole = path;
  // Up to the last '/', or "/" itself; a name with no '/' is relative, never
  // the held directory's (its path is absolute).
  std::string_view dir = whole.substr(0, std::max<size_t>(whole.rfind('/'), 1));
  if (dir != g_held->dir_path) {
    return Own<OpenDirectoryCall>(g_held->open_directory)(path, fd);
  }
  absl::StatusOr<FileDescriptor> opened =
      BackingOpenat(g_held->dir, ".", O_RDONLY | O_DIRECTORY);
  if (!opened.ok()) {
    *fd = -1;
    errno = StatusToErrno(opened.status());
    return SQLITE_CANTOPEN;
  }
  *fd = FdAccess::Release(*std::move(opened));
  return SQLITE_OK;
}

// One replaced call: its name in the unix VFS's table, the replacement, and
// whether SQLite has its own.
struct Replaced {
  const char *absl_nonnull name;
  sqlite3_syscall_ptr call;
  bool has_own;
};

constexpr const char *kReplacedNames[] = {"open",  "access", "stat",
                                          "lstat", "unlink", "openDirectory"};

// Puts SQLite's own calls back, then lets go of what Install held.
void Uninstall(sqlite3_vfs *absl_nonnull unix_vfs) {
  // A null call puts the table's default back (sqlite.org/c3ref/vfs.html).
  for (const char *name : kReplacedNames) {
    (void)unix_vfs->xSetSystemCall(unix_vfs, name, nullptr);
  }
  delete std::exchange(g_held, nullptr);
}

}  // namespace

absl::StatusOr<std::unique_ptr<SqliteFilesAt>> SqliteFilesAt::Install(
    FileDescriptor dir, std::string dir_path) {
  if (g_held != nullptr) {
    return FailedPreconditionErrorBuilder()
           << "SQLite's calls are already made on a held directory";
  }
  sqlite3_vfs *unix_vfs = sqlite3_vfs_find("unix");
  // xGetSystemCall and xSetSystemCall came with version 3 of sqlite3_vfs.
  constexpr int kSystemCallsVersion = 3;
  if (unix_vfs == nullptr || unix_vfs->iVersion < kSystemCallsVersion) {
    return InternalErrorBuilder()
           << "SQLite has no unix VFS with xSetSystemCall";
  }
  auto held = std::make_unique<Held>();
  held->dir = std::move(dir);
  held->dir_path = std::move(dir_path);
  // Each by the name of its member: a table of their addresses, beside the
  // names that SQLite is given, would not show that SQLite stores in none of
  // them.
  held->open = unix_vfs->xGetSystemCall(unix_vfs, "open");
  held->access = unix_vfs->xGetSystemCall(unix_vfs, "access");
  held->stat = unix_vfs->xGetSystemCall(unix_vfs, "stat");
  held->lstat = unix_vfs->xGetSystemCall(unix_vfs, "lstat");
  held->unlink = unix_vfs->xGetSystemCall(unix_vfs, "unlink");
  held->open_directory = unix_vfs->xGetSystemCall(unix_vfs, "openDirectory");
  Replaced replaced[] = {
      {.name = "open",
       .call = Generic(&Open),
       .has_own = held->open != nullptr},
      {.name = "access",
       .call = Generic(&Access),
       .has_own = held->access != nullptr},
      {.name = "stat",
       .call = Generic(&Stat),
       .has_own = held->stat != nullptr},
      {.name = "lstat",
       .call = Generic(&Lstat),
       .has_own = held->lstat != nullptr},
      {.name = "unlink",
       .call = Generic(&Unlink),
       .has_own = held->unlink != nullptr},
      {.name = "openDirectory",
       .call = Generic(&OpenDirectory),
       .has_own = held->open_directory != nullptr},
  };
  for (const Replaced &call : replaced) {
    if (!call.has_own) {
      return InternalErrorBuilder()
             << "SQLite's unix VFS has no call " << call.name;
    }
  }
  // Every one of SQLite's own calls is known before the first is replaced.
  g_held = held.release();
  for (const Replaced &call : replaced) {
    if (unix_vfs->xSetSystemCall(unix_vfs, call.name, call.call) != SQLITE_OK) {
      Uninstall(unix_vfs);
      return InternalErrorBuilder()
             << "SQLite refused to replace its call " << call.name;
    }
  }
  return std::unique_ptr<SqliteFilesAt>(new SqliteFilesAt());
}

absl::Status SqliteFilesAt::Reaches(const sqlite3::Connection &db) {
  if (g_held == nullptr) {
    return FailedPreconditionErrorBuilder()
           << "SQLite's calls are not made on a held directory";
  }
  // NULL for no such database (none here: "main" always is), "" for a
  // temporary or in-memory one.
  std::string_view main =
      absl::NullSafeStringView(sqlite3_db_filename(db.Get(), "main"));
  if (NameInDir(main).has_value()) return absl::OkStatus();
  return FailedPreconditionErrorBuilder()
         << "SQLite names the database " << main << ", not a file in "
         << g_held->dir_path << ": its calls on it would go by path";
}

SqliteFilesAt::Place SqliteFilesAt::PlaceOf(std::string_view path) {
  std::optional<std::string_view> name =
      g_held == nullptr ? std::nullopt : NameInDir(path);
  if (!name.has_value()) return {.dir = DirFd::kCwd, .name = path};
  return {.dir = g_held->dir, .name = *name};
}

SqliteFilesAt::~SqliteFilesAt() { Uninstall(sqlite3_vfs_find("unix")); }

}  // namespace bedrock
