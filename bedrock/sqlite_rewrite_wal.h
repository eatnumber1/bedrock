// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// For a program that may start after a sync of its database's log failed, on
// the same boot. Linux then leaves the pages that did not reach the disk in
// memory, marked as written (fs/ext4/page-io.c:ext4_finish_bio, Linux v6.18),
// and no later fsync writes them. SQLite's recovery reads those pages, takes
// the transactions in them for committed, and its checkpoint copies them to the
// database: a power loss may then leave half of that copy and a log that lacks
// what it needs to mend it.
#ifndef BEDROCK_SQLITE_REWRITE_WAL_H_
#define BEDROCK_SQLITE_REWRITE_WAL_H_

#include <string_view>

#include "absl/status/status.h"

namespace bedrock {

// Writes the bytes that the -wal of the database at the path `database` has
// over themselves, and syncs them: once this is OK, what SQLite's recovery
// reads is on the disk. OK too if there is no -wal. Call it before the program
// opens the database, and let nothing open the database if it fails. Nobody
// else may have the database open. A crash in it changes no byte of the file.
// An installed SqliteFilesAt says where the file is.
absl::Status RewriteWal(std::string_view database);

}  // namespace bedrock

#endif  // BEDROCK_SQLITE_REWRITE_WAL_H_
