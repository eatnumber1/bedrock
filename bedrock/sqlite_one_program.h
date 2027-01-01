// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_SQLITE_ONE_PROGRAM_H_
#define BEDROCK_SQLITE_ONE_PROGRAM_H_

#include <memory>

#include "absl/base/nullability.h"
#include "absl/status/statusor.h"
#include "bedrock/sqlite.h"

namespace bedrock::sqlite3 {

// A database that only this program has open, with any number of connections.
// They share the index of its log in plain memory, not in a mapped -shm file,
// so a full disk gives no SIGBUS, and a write to it does not wait for the disk.
//
// While a connection is open, others are kept out, also one that this program
// makes in another way: SQLite tries for ten seconds and says SQLITE_PROTOCOL,
// or SQLITE_BUSY at once to an only user. If one of those was first, Connect
// is Unavailable, or the first statement if the database is still empty.
//
// Thread-safe. Each connection is for one thread at a time.
class OneProgramDatabase {
 public:
  // `factory` has no VFS, and is not for an only user. InvalidArgument if so.
  static absl::StatusOr<absl_nonnull std::unique_ptr<OneProgramDatabase>> Make(
      ConnectionFactory factory);

  OneProgramDatabase(const OneProgramDatabase &) = delete;
  OneProgramDatabase &operator=(const OneProgramDatabase &) = delete;
  OneProgramDatabase(OneProgramDatabase &&) = delete;
  OneProgramDatabase &operator=(OneProgramDatabase &&) = delete;
  // Its connections are closed by then.
  ~OneProgramDatabase();

  // After a sync of the log that failed, each later one fails with the same
  // code, for every connection, also one made later, as long as this lives: no
  // commit is said to be durable, and no checkpoint copies what the disk may
  // lack (sqlite_log_syncs.h). Still open: a program that starts again without
  // a reboot is not told.
  absl::StatusOr<Connection> Connect();

 private:
  class Vfs;

  OneProgramDatabase(ConnectionFactory factory,
                     absl_nonnull std::unique_ptr<Vfs> vfs);

  ConnectionFactory factory_;
  absl_nonnull std::unique_ptr<Vfs> vfs_;
};

}  // namespace bedrock::sqlite3

#endif  // BEDROCK_SQLITE_ONE_PROGRAM_H_
