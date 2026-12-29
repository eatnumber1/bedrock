// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The wrappers of getenv(3), setenv(3) and unsetenv(3): the thin layer
// (syscalls.h) for the environment, in a library of its own so that a program
// that may read no variable can link the rest without them.
#ifndef BEDROCK_SYSCALLS_ENVIRONMENT_H_
#define BEDROCK_SYSCALLS_ENVIRONMENT_H_

#include <optional>
#include <string>
#include <string_view>

#include "absl/status/status.h"

namespace bedrock::syscalls {

// These hold EnvironmentMutex (environment_entries.h) and give copies. A child
// of a fork(2) of a process with more threads may not call them before its exec
// (another thread may have held the mutex).
// getenv: the value of `name`, or nullopt if it is not set.
std::optional<std::string> getenv(std::string_view name);
// setenv: a variable that is set already keeps its value unless `overwrite`.
absl::Status setenv(std::string_view name, std::string_view value,
                    bool overwrite);
absl::Status unsetenv(std::string_view name);

}  // namespace bedrock::syscalls

// Code in namespace dcfs writes these names unqualified.
namespace dcfs {
// NOLINTNEXTLINE(google-build-using-namespace): they moved out of dcfs.
using namespace bedrock;
}  // namespace dcfs

#endif  // BEDROCK_SYSCALLS_ENVIRONMENT_H_
