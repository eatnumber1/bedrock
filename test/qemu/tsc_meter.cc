// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "test/qemu/tsc_meter.h"

#include <cstdint>
#include <ctime>
#include <limits>

#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "bedrock/status.h"
#include "bedrock/syscalls.h"

namespace dcfs {
namespace {

struct Moment {
  uint64_t ticks;
  absl::Duration clock;
};

// Of a few readings, the one whose clock was read in the fewest ticks: a busy
// machine can stop the process for milliseconds between the two.
absl::StatusOr<Moment> ReadBoth() {
  // chosen: 8. Each takes about a microsecond, and one that is not interrupted
  // is enough.
  constexpr int kReadings = 8;
  Moment best = {};
  uint64_t fewest = std::numeric_limits<uint64_t>::max();
  for (int i = 0; i < kReadings; ++i) {
    uint64_t before = __builtin_ia32_rdtsc();
    ASSIGN_OR_RETURN(struct timespec now,
                     // NOLINTNEXTLINE(misc-include-cleaner): <ctime> has it
                     syscalls::clock_gettime(CLOCK_MONOTONIC));
    uint64_t took = __builtin_ia32_rdtsc() - before;
    if (took >= fewest) continue;
    fewest = took;
    best = {.ticks = before + (took / 2),
            .clock = absl::DurationFromTimespec(now)};
  }
  return best;
}

}  // namespace

absl::StatusOr<TscMeter> TscMeter::Start() {
  TscMeter meter;
  ASSIGN_OR_RETURN(Moment start, ReadBoth());
  meter.ticks_ = start.ticks;
  meter.clock_ = start.clock;
  return meter;
}

absl::StatusOr<uint32_t> TscMeter::Khz() const {
  ASSIGN_OR_RETURN(Moment end, ReadBoth());
  uint64_t ticks = end.ticks - ticks_;
  absl::Duration time = end.clock - clock_;
  double khz = static_cast<double>(ticks) / absl::ToDoubleMilliseconds(time);
  if (time <= absl::ZeroDuration() || khz < 1 ||
      khz > std::numeric_limits<uint32_t>::max()) {
    return InternalErrorBuilder()
           << "the TSC moved by " << ticks << " in " << time;
  }
  return static_cast<uint32_t>(khz);
}

}  // namespace dcfs
