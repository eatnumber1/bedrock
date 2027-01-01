// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// A database, its -wal and its -shm, reached by SQLite with *at calls on their
// directory's descriptor, never by path: for a program that mounts something
// over that path, or that must not follow it once it may have changed. The unix
// VFS opens the -shm and the directory itself, not through xOpen (os_unix.c:
// unixOpenSharedMemory, openDirectory), so a VFS wrapping xOpen cannot reach
// them; its table of system calls, which xSetSystemCall replaces
// (sqlite.org/c3ref/vfs.html), reaches every one. The table is the
// process's: one SqliteFilesAt at a time.
#ifndef BEDROCK_SQLITE_FILES_AT_H_
#define BEDROCK_SQLITE_FILES_AT_H_

#include <memory>
#include <string>
#include <string_view>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "bedrock/fd.h"
#include "bedrock/sqlite.h"

namespace bedrock {

class SqliteFilesAt {
 public:
  // Installs the calls for the directory `dir`, whose canonical path (no
  // symbolic link, no "." or "..", as SQLite's unixFullPathname makes the
  // names it keeps) is `dir_path`. FailedPrecondition if one is installed.
  // For a program that runs as root: SQLite is told that it may read and write
  // whatever exists there. SQLite's other calls, such as "pread", stay as they
  // are, also if the program has replaced them.
  static absl::StatusOr<std::unique_ptr<SqliteFilesAt>> Install(
      FileDescriptor dir, std::string dir_path);

  // OK if SQLite names `db`'s main database in the directory the installed
  // SqliteFilesAt holds (FailedPrecondition if none is), so that
  // its calls on it, its -wal and its -shm are the held directory's.
  // FailedPrecondition, naming SQLite's name, if not: a bind mount, a
  // deleted directory or a name that is not canonical would leave those
  // calls going by path. Check it once the database is open.
  static absl::Status Reaches(const sqlite3::Connection &db);

  // Where SQLite's calls reach `path`: in the directory of the installed
  // SqliteFilesAt, if there is one and SQLite names a file of it so. For
  // another's call on a file of SQLite's, as long as `path` is there.
  struct Place {
    DirFd dir;
    std::string_view name;
  };
  static Place PlaceOf(std::string_view path);

  // Puts SQLite's own calls back. Only once no connection is open: an open
  // database's later calls would go by path again.
  ~SqliteFilesAt();

  SqliteFilesAt(const SqliteFilesAt &) = delete;
  SqliteFilesAt &operator=(const SqliteFilesAt &) = delete;
  SqliteFilesAt(SqliteFilesAt &&) = delete;
  SqliteFilesAt &operator=(SqliteFilesAt &&) = delete;

 private:
  SqliteFilesAt() = default;
};

}  // namespace bedrock

#endif  // BEDROCK_SQLITE_FILES_AT_H_
