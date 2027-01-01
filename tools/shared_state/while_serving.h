// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Which functions of a program may run while it serves.
#ifndef BEDROCK_TOOLS_SHARED_STATE_WHILE_SERVING_H_
#define BEDROCK_TOOLS_SHARED_STATE_WHILE_SERVING_H_

#include <string>
#include <string_view>

#include "absl/container/btree_map.h"
#include "absl/status/statusor.h"
#include "tools/shared_state/index.h"

namespace bedrock {

// The functions, and why each may: all but main and what runs by direct calls
// from there alone. The program serves while one call, of `serving`, runs, and
// it is an error if main does not come to one.
using WhileServing = absl::btree_map<std::string, std::string>;
absl::StatusOr<WhileServing> FunctionsWhileServing(const ProgramIndex &index,
                                                   std::string_view serving);

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_SHARED_STATE_WHILE_SERVING_H_
