// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// guest_facts: prints what a guest has of its own, a line `FACT NAME VALUE` for
// each, for snapshot_test, which compares guests that resumed and one that
// booted.
#include <cstdint>
#include <ctime>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_join.h"
#include "absl/time/time.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/files.h"
#include "test/qemu/null_terminated_span.h"
#include "test/qemu/tsc_meter.h"

namespace dcfs {
namespace {

void Print(std::string_view name, std::string_view value) {
  absl::PrintF("FACT %s %s\n", name, value);
}

absl::Status PrintFile(std::string_view name, std::string_view path) {
  ASSIGN_OR_RETURN(std::string text, ReadFileToString(path));
  Print(name, absl::StripAsciiWhitespace(text));
  return absl::OkStatus();
}

// How often the TSC ticks in a millisecond of the guest's clock. The loop is a
// test's work: it ends by what it reads of the clock.
absl::Status PrintTscKhz() {
  // chosen: 200 ms, against which the two readings of TscMeter are apart by far
  // less than a thousandth.
  constexpr absl::Duration kWindow = absl::Milliseconds(200);
  auto now = []() -> absl::StatusOr<absl::Duration> {
    ASSIGN_OR_RETURN(struct timespec time,
                     // NOLINTNEXTLINE(misc-include-cleaner): <ctime> has it
                     syscalls::clock_gettime(CLOCK_MONOTONIC));
    return absl::DurationFromTimespec(time);
  };
  ASSIGN_OR_RETURN(TscMeter meter, TscMeter::Start());
  ASSIGN_OR_RETURN(absl::Duration start, now());
  absl::Duration end = start;
  while (end - start < kWindow) {
    ASSIGN_OR_RETURN(end, now());
  }
  ASSIGN_OR_RETURN(uint32_t khz, meter.Khz());
  Print("tsc_khz", absl::StrCat(khz));
  return absl::OkStatus();
}

absl::Status Run(std::span<const std::string_view> environment) {
  RETURN_IF_ERROR(PrintFile("cmdline", "/proc/cmdline"));
  Print("environment", absl::StrJoin(environment, " "));
  ASSIGN_OR_RETURN(std::vector<std::string> disks, ListDirectory("/sys/block"));
  Print("disks", absl::StrJoin(disks, " "));
  RETURN_IF_ERROR(PrintFile("clocksource",
                            "/sys/devices/system/clocksource/clocksource0/"
                            "current_clocksource"));
  RETURN_IF_ERROR(PrintFile("boot_id", "/proc/sys/kernel/random/boot_id"));
  ASSIGN_OR_RETURN(struct timespec wall,
                   // NOLINTNEXTLINE(misc-include-cleaner): <ctime> has it
                   syscalls::clock_gettime(CLOCK_REALTIME));
  Print("wall", absl::StrFormat("%d", wall.tv_sec));
  return PrintTscKhz();
}

}  // namespace
}  // namespace dcfs

int main(int /*argc*/, char *absl_nonnull *absl_nonnull /*argv*/,
         char *absl_nullable *absl_nonnull envp) {
  std::vector<std::string_view> environment;
  for (std::string_view entry : dcfs::NullTerminatedSpan(envp)) {
    environment.push_back(entry);
  }
  absl::Status status = dcfs::Run(environment);
  if (status.ok()) return 0;
  absl::PrintF("guest_facts: %v\n", status);
  return 1;
}
