// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The guard as the hook runs it: a copy of the program in a directory of the
// main checkout that git ignores. Bazel cannot build it for each command.
// Beside it is the text of MODULE.bazel that says which bedrock it was built
// from. A copy of another bedrock goes on judging by the rules it has, and says
// that it is old.
#ifndef BEDROCK_TOOLS_AGENTS_INSTALLED_GUARD_H_
#define BEDROCK_TOOLS_AGENTS_INSTALLED_GUARD_H_

#include <string>
#include <string_view>

#include "absl/status/status.h"
#include "absl/status/statusor.h"

namespace bedrock {

// The directory in the main checkout.
inline constexpr std::string_view kGuardDirectory = ".guard";
inline constexpr std::string_view kGuardName = "bash_guard";
inline constexpr std::string_view kPinName = "bedrock_pin";

// The call in the MODULE.bazel of the checkout `root` that says which bedrock
// it uses, as `git_override(...)`.
absl::StatusOr<std::string> PinOf(std::string_view root);

// Installs `program`, the text of a guard that was built from the bedrock of
// `pin`, in the checkout `main`. An error if `main` pins another; what was
// installed then stays.
absl::Status InstallGuard(std::string_view main, std::string_view program,
                          std::string_view pin);

// OK if `program`, the path of an installed guard, was built from the bedrock
// that its checkout pins now.
absl::Status CheckIsCurrent(std::string_view program);

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_AGENTS_INSTALLED_GUARD_H_
