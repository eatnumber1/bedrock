// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The rules on git commands that lose work or skip a check.
#ifndef BEDROCK_TOOLS_AGENTS_GIT_RULES_H_
#define BEDROCK_TOOLS_AGENTS_GIT_RULES_H_

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/functional/function_ref.h"
#include "groundrules/refusal.h"
#include "tools/agents/shell_command.h"

namespace bedrock {

struct GitCommand {
  std::string subcommand = {};
  std::vector<std::string> arguments = {};
  // Where it works, or empty if that is not known.
  std::string directory = {};
};

// Reads `words`, a command that git runs in `directory` (empty if that is not
// known). nullopt if it is no git command, or one with no subcommand.
std::optional<GitCommand> ReadGitCommand(std::span<const std::string> words,
                                         std::string_view directory);

// Whether `command` leaves no changed tracked file for a later reset to lose.
bool CleansTree(const GitCommand &command);

// The refusal of a `git reset --hard` where `is_dirty` says that its directory
// has changes.
std::optional<groundrules::Refusal> CheckResetHard(
    const GitCommand &command,
    absl::FunctionRef<bool(const std::string &directory)> is_dirty);

// The refusal of a `git commit` or `git merge` among `commands` that skips the
// commit-msg hook.
std::optional<groundrules::Refusal> CheckSkippedHook(
    std::span<const RunCommand> commands);

// The refusal of a `git stash drop` or `git stash pop` that names no entry, or
// that follows a stash of the same list of commands: a stash that failed, or
// that found nothing to save, leaves an older entry as the newest.
std::optional<groundrules::Refusal> CheckStash(
    std::span<const SimpleCommand> commands);

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_AGENTS_GIT_RULES_H_
