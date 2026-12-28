// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The shared rules that a project leaves out, each with its reason.
#ifndef GROUNDRULES_LEFT_OUT_H_
#define GROUNDRULES_LEFT_OUT_H_

#include <string>
#include <string_view>

#include "absl/container/btree_map.h"
#include "absl/status/statusor.h"

namespace groundrules {

// The reasons by the path of the rule file, docs/rules/TOPIC/NAME.md.
using LeftOut = absl::btree_map<std::string, std::string>;

// Reads lines `TOPIC/NAME: REASON`. An error is InvalidArgument and quotes the
// line that is not so.
absl::StatusOr<LeftOut> ParseLeftOut(std::string_view text);

}  // namespace groundrules

#endif  // GROUNDRULES_LEFT_OUT_H_
