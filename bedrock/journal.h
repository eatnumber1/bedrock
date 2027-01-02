// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The journal's own protocol: entries with fields of their own, by which
// journalctl(1) finds and explains them.
// https://systemd.io/JOURNAL_NATIVE_PROTOCOL/
#ifndef BEDROCK_JOURNAL_H_
#define BEDROCK_JOURNAL_H_

#include <sys/stat.h>

#include <string>
#include <string_view>
#include <utility>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "bedrock/fd.h"

namespace bedrock {

// source: systemd-journald.service(8), "SOCKETS"
inline constexpr std::string_view kJournalSocket =
    "/run/systemd/journal/socket";

// Adds a field to `entry`. `value` can be any bytes, and `name` is of capital
// letters, digits and underscores: systemd.journal-fields(7) has those with a
// meaning.
void AddJournalField(std::string &entry, std::string_view name,
                     std::string_view value);

// Whether `output` is the stream that `journal_stream` names, the value of
// systemd's variable JOURNAL_STREAM: then the program's entries belong in the
// journal. That the variable is set says nothing, as the programs that a
// service starts inherit it: systemd.exec(5).
bool IsJournalStream(std::string_view journal_stream,
                     const struct stat &output);

class Journal {
 public:
  // Fails if nothing listens at `socket`.
  static absl::StatusOr<Journal> Connect(
      std::string_view socket = kJournalSocket);

  // Sends one entry, which is what AddJournalField made. One that is too large
  // for a datagram fails with EMSGSIZE.
  absl::Status Send(std::string_view entry);

 private:
  explicit Journal(FileDescriptor socket) : socket_(std::move(socket)) {}

  FileDescriptor socket_;
};

}  // namespace bedrock

#endif  // BEDROCK_JOURNAL_H_
