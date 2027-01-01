// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// RewriteWal (bedrock/sqlite_rewrite_wal.cc), as it is, over any answers of
// the calls that it makes (proof_only/log_file_stubs.cc) and any log of up to
// kMostLogBytes bytes. Not covered: the name of the log, and a log that is
// longer than one read asks for; the reads that end early stand for that.
#include <cstddef>

#include "absl/status/status.h"
#include "bedrock/proof/proved_test.h"
#include "bedrock/sqlite_proof/log_file.h"
#include "bedrock/sqlite_rewrite_wal.h"

namespace bedrock {
namespace {

PROOF(RewriteWalProofTest, OkMeansThatEveryByteIsOnTheDisk) {
  g_log_file = {};
  g_log_file.missing = Either("missing");
  g_log_file.size = Any32UpTo("size", kMostLogBytes);
  for (char &byte : g_log_file.bytes) byte = static_cast<char>(Any32("byte"));

  absl::Status status = RewriteWal("c.db");

  bool whole = g_log_file.size == kMostLogBytes;
  EXPECT_EQ(status.ok(), !g_log_file.failed);
  EXPECT_TRUE(!status.ok() || g_log_file.missing || g_log_file.synced);
  EXPECT_FALSE(g_log_file.changed);
  EXPECT_EQ(g_log_file.open, 0);
  SOMETIMES(status.ok() && g_log_file.synced && whole);
  SOMETIMES(status.ok() && g_log_file.missing);
  SOMETIMES(!status.ok());
}

}  // namespace
}  // namespace bedrock
