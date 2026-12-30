// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef TEST_QEMU_WORKLOAD_SEED_H_
#define TEST_QEMU_WORKLOAD_SEED_H_

#include <string>
#include <string_view>

#include "absl/algorithm/container.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/str_cat.h"
#include "bedrock/status.h"

namespace dcfs {

// DCFS_SEED is a decimal workload seed. UML's hexadecimal kernel seed is
// independent. An unset or empty value leaves the workload's default in use.
inline absl::StatusOr<std::string> WorkloadSeedWord(std::string_view seed) {
  if (seed.empty()) return std::string();
  if (!absl::c_all_of(seed, absl::ascii_isdigit)) {
    return bedrock::InvalidArgumentErrorBuilder()
           << "DCFS_SEED='" << seed << "' is not a number";
  }
  return absl::StrCat("workload_seed=", seed);
}

}  // namespace dcfs

#endif  // TEST_QEMU_WORKLOAD_SEED_H_
