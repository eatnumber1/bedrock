// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// This process's own environment as a map. For one variable, use
// syscalls::getenv (bedrock/syscalls_environment.h).
#ifndef DCFS_BEDROCK_ENVIRONMENT_H_
#define DCFS_BEDROCK_ENVIRONMENT_H_

#include <string>

#include "absl/container/flat_hash_map.h"

namespace bedrock {

// Every variable of this process's environment as it stands now, read under the
// mutex of syscalls::setenv; of a name that is there twice the first, as
// getenv(3) has it.
absl::flat_hash_map<std::string, std::string> ReadEnvironment();

}  // namespace bedrock

// Code in namespace dcfs writes these names unqualified.
namespace dcfs {
// NOLINTNEXTLINE(google-build-using-namespace): they moved out of dcfs.
using namespace bedrock;
}  // namespace dcfs

#endif  // DCFS_BEDROCK_ENVIRONMENT_H_
