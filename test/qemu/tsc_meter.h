// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef TEST_QEMU_TSC_METER_H_
#define TEST_QEMU_TSC_METER_H_

#include <cstdint>

#include "absl/status/statusor.h"
#include "absl/time/time.h"

namespace dcfs {

// The rate of this machine's TSC, which is a TCG guest's too. The kernel does
// not tell it, so it is measured over the time from Start to Khz.
class TscMeter {
 public:
  static absl::StatusOr<TscMeter> Start();
  absl::StatusOr<uint32_t> Khz() const;

 private:
  // The TSC and CLOCK_MONOTONIC at one moment.
  uint64_t ticks_ = 0;
  absl::Duration clock_;
};

}  // namespace dcfs

#endif  // TEST_QEMU_TSC_METER_H_
