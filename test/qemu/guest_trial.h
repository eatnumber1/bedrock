// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef TEST_QEMU_GUEST_TRIAL_H_
#define TEST_QEMU_GUEST_TRIAL_H_

#include <cstddef>
#include <optional>
#include <string_view>

namespace dcfs {

struct GuestTrialStats {
  size_t cases = 0;
  size_t skips = 0;
  std::optional<double> real_seconds;
};

// Counts distinct guest checks and adds the runner's elapsed time over its
// boots and shards. The runner measures elapsed time on the host.
GuestTrialStats ReadGuestTrialStats(std::string_view output);

}  // namespace dcfs

#endif  // TEST_QEMU_GUEST_TRIAL_H_
