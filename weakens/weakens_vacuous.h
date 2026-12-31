// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Test targets left out of a build, which the weakens check reads as no
// weakening when their dependencies show that they check nothing there. The
// rule is above the code that reads them (weakens_vacuous.cc).
#ifndef GROUNDRULES_WEAKENS_WEAKENS_VACUOUS_H_
#define GROUNDRULES_WEAKENS_WEAKENS_VACUOUS_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "absl/container/flat_hash_set.h"
#include "absl/functional/function_ref.h"
#include "absl/status/statusor.h"
#include "weakens/weakens.h"
#include "weakens/weakens_config.h"

namespace groundrules {

// Where a file is read: at the parent of the range, at the parent of the
// judged commit, or at that commit.
enum class ReadAt { kRangeParent, kParent, kCommit };

// The file `path` of the repository there, or none when it is not.
using ReadFile = absl::FunctionRef<absl::StatusOr<std::optional<std::string>>(
    ReadAt at, std::string_view path)>;

// The kChangedValue findings for the `target_compatible_with` and
// `exec_compatible_with` of the test targets that a change of the BUILD file
// `file` leaves out of a build they were in, unless the target depended, at
// the range's parent, on what leaves it nothing to check there. `macros` are
// those that make tests, besides the ones named `_test`.
absl::StatusOr<std::vector<WeakensFinding>> LeftOutFindings(
    const FileDiff &file, const absl::flat_hash_set<std::string> &macros,
    const WeakensConfig &config, ReadFile read);

}  // namespace groundrules

#endif  // GROUNDRULES_WEAKENS_WEAKENS_VACUOUS_H_
