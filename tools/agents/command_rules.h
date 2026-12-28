// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The rules on commands that have a better way: sed in place and a test run by
// hand.
#ifndef BEDROCK_TOOLS_AGENTS_COMMAND_RULES_H_
#define BEDROCK_TOOLS_AGENTS_COMMAND_RULES_H_

#include <optional>
#include <span>

#include "groundrules/refusal.h"
#include "tools/agents/shell_command.h"

namespace bedrock {

// The refusal of a sed among `commands` that edits files in place.
std::optional<groundrules::Refusal> CheckSedInPlace(
    std::span<const RunCommand> commands);

// The refusal of a command among `commands` that runs a test outside Bazel,
// known by its name: `x_test`, `x_test.py`, `x_test.sh`, pytest or unittest.
std::optional<groundrules::Refusal> CheckDirectTest(
    std::span<const RunCommand> commands);

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_AGENTS_COMMAND_RULES_H_
