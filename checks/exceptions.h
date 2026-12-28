// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What a project lets be broken of the checks of this directory: one list, for
// those that read a file (source_checks.h) and those that read the whole tree
// (tree_checks.h).
#ifndef GROUNDRULES_CHECKS_EXCEPTIONS_H_
#define GROUNDRULES_CHECKS_EXCEPTIONS_H_

#include <string>
#include <string_view>
#include <vector>

#include "absl/status/statusor.h"
#include "groundrules/refusal.h"

namespace groundrules {

// A row of the list: `path` may break the check `check` `count` times.
struct Exception {
  std::string path;  // kEveryFile turns the check off
  std::string reason;
  std::string check;
  int count = 0;
};

inline constexpr std::string_view kEveryFile = "*";

// The rows of `text`, a list whose rows are `PATH | REASON | CHECK | COUNT`. It
// has the line `# shrink-only: bar-count`, or that with `approval=russ`, so
// that grows_tool refuses a row that is added without a reason in the commit's
// message (docs/rules/process/test-weakening.md, "Lists that only shrink"). An
// error says which line has no reason, names none of `checks` or one of
// ChecksWithoutExceptions() (check_names.h), or is of another form.
absl::StatusOr<std::vector<Exception>> ParseExceptions(
    std::string_view text, const std::vector<std::string_view> &checks);

// Whether `exceptions` turn `check` off.
bool IsOff(std::string_view check, const std::vector<Exception> &exceptions);

// What is left of `found`, all that `check` refuses of `path`. If the file
// breaks the check more often than its row lets it, that is everything found,
// as nobody knows which of them is new. If it breaks it less often, it is
// refused so that its row goes down.
std::vector<Refusal> AfterExceptions(std::string_view check,
                                     std::string_view path,
                                     std::vector<Refusal> found,
                                     const std::vector<Exception> &exceptions);

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_EXCEPTIONS_H_
