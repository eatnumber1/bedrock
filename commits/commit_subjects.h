// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The check of commit messages (docs/rules/style/commit-subject.md and
// commit-body.md): columns, the final trailer block and the Co-Authored-By
// trailer. commits/commit_subjects_main.cc is its command.
#ifndef GROUNDRULES_COMMITS_COMMIT_SUBJECTS_H_
#define GROUNDRULES_COMMITS_COMMIT_SUBJECTS_H_

#include <string>
#include <string_view>
#include <vector>

#include "groundrules/refusal.h"
#include "weakens/command_runner.h"

namespace groundrules {

// The width of a subject or body line in bytes:
// docs/rules/style/commit-subject.md. Columns are bytes (LC_ALL=C), the same as
// columns while names and messages are ASCII.
inline constexpr size_t kMaxCommitColumns = 72;

struct CommitMessage {
  std::string hash;  // `-` where the input has none
  std::string subject;
  std::string body;  // the lines after the subject, possibly empty
};

// The refusals for the columns of `message`.
std::vector<Refusal> CheckCommitColumns(const CommitMessage &message);

// The refusals for the trailers of `message`: git's own reading of its final
// trailer block (git-interpret-trailers(1)) is asked of `runner`.
std::vector<Refusal> CheckCommitTrailers(const CommitMessage &message,
                                         CommandRunner &runner);

// Splits NUL-terminated records, each `HASH<TAB>SUBJECT`, a newline and the
// body (as `git log -z --format='%h%x09%B'` prints them).
std::vector<CommitMessage> ParseCommitMessages(std::string_view text);

// One message per line, `HASH<TAB>SUBJECT`: no body.
std::vector<CommitMessage> ParseCommitLog(std::string_view text);

// Every refusal for `messages`; with `trailers`, for their trailers too.
std::vector<Refusal> CheckCommitMessages(
    const std::vector<CommitMessage> &messages, bool trailers,
    CommandRunner &runner);

}  // namespace groundrules

namespace dcfs {
// NOLINTNEXTLINE(google-build-using-namespace): they moved out of dcfs.
using namespace groundrules;
}  // namespace dcfs

#endif  // GROUNDRULES_COMMITS_COMMIT_SUBJECTS_H_
