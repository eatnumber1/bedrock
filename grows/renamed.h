// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Which of the new functions in the lists of those that nothing proves are old
// ones under another name or in another place: what the function says is word
// for word the same (docs/rules/process/test-weakening.md, `body`).
#ifndef GROUNDRULES_GROWS_RENAMED_H_
#define GROUNDRULES_GROWS_RENAMED_H_

#include <compare>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace groundrules {

struct ListedFunction {
  std::string list;  // the path of the list
  std::string name;
  std::string body;  // the hash of what it says
  friend bool operator==(const ListedFunction &,
                         const ListedFunction &) = default;
};

// The function of the row `NAME body=HASH`, or none if it is no such row.
std::optional<ListedFunction> ReadListedFunction(std::string_view list,
                                                 std::string_view row);

// Those of `after` that are not in `before`, and for each of which another with
// the same body went: one that goes lets one come.
std::vector<ListedFunction> OnlyRenamed(
    const std::vector<ListedFunction> &before,
    const std::vector<ListedFunction> &after);

}  // namespace groundrules

#endif  // GROUNDRULES_GROWS_RENAMED_H_
