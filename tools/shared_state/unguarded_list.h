// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The list of what the requests of a program share and nothing guards yet:
//
//   # shrink-only: bars:2
//   NAME|KIND|REASON
//
// It is also the list of the fields by which a value may pass from one request
// to another, whose rows have a kind of their own and are not judged here.
#ifndef BEDROCK_TOOLS_SHARED_STATE_UNGUARDED_LIST_H_
#define BEDROCK_TOOLS_SHARED_STATE_UNGUARDED_LIST_H_

#include <string>
#include <string_view>
#include <vector>

#include "tools/shared_state/judge.h"

namespace bedrock {

// What is wrong between the findings and `list`, for a person: a finding that
// it has not, a row that is no finding, and a list that could grow.
std::vector<std::string> CompareWithList(
    const std::vector<SharedFinding> &findings, std::string_view list);

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_SHARED_STATE_UNGUARDED_LIST_H_
