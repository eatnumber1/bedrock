// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef DCFS_TOOLS_BLOCKING_REPORT_H_
#define DCFS_TOOLS_BLOCKING_REPORT_H_

#include <string>
#include <string_view>

#include "absl/container/btree_set.h"

namespace dcfs {

// What is wrong with a report of ReportText that should have the calls
// `expected` (`COROUTINE -> CALL`) and no other: empty if nothing is. The line
// of the report that begins with `fix: ` is its advice on each.
std::string ReportProblems(std::string_view report,
                           const absl::btree_set<std::string> &expected);

}  // namespace dcfs

#endif  // DCFS_TOOLS_BLOCKING_REPORT_H_
