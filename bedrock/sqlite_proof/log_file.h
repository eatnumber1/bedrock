// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What the stand-ins for the calls of bedrock/sqlite_rewrite_wal.cc
// (proof_only/log_file_stubs.cc) keep of the log, for its proof.
#ifndef BEDROCK_SQLITE_PROOF_LOG_FILE_H_
#define BEDROCK_SQLITE_PROOF_LOG_FILE_H_

#include <array>
#include <cstddef>

namespace bedrock {

// chosen: a first, a middle and a last byte, each of which a call may end at.
inline constexpr size_t kMostLogBytes = 3;

struct LogFile {
  std::array<char, kMostLogBytes> bytes = {};
  size_t size = 0;
  bool missing = false;
  // Written over, by any write.
  std::array<bool, kMostLogBytes> written = {};
  // Every byte was written before a sync that did not fail.
  bool synced = false;
  // A write had another byte than the file has there, or one past its end.
  bool changed = false;
  // A call failed, but for the open of a file that is missing.
  bool failed = false;
  int open = 0;
};
inline LogFile g_log_file;

}  // namespace bedrock

#endif  // BEDROCK_SQLITE_PROOF_LOG_FILE_H_
