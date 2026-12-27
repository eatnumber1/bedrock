// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef TEST_QEMU_RUN_QEMU_GUEST_H_
#define TEST_QEMU_RUN_QEMU_GUEST_H_

// QEMU while it runs: its console, copied as it comes, and its end.
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/time/time.h"

namespace dcfs {

// How to end a boot that a real power cut ends (--kill-on).
struct PowerCut {
  // The line of the console at which QEMU is killed (SIGKILL: no flush, no
  // shutdown). What the guest had completed to the disks stays in the images;
  // its page cache is gone.
  std::string marker;
  // How long the guest may take to print it, a guard against a hang.
  absl::Duration limit;
};

struct GuestCommand {
  std::vector<std::string> argv;
  std::vector<std::string> variables;  // the whole environment, NAME=value
  std::string log;  // the file that the console is appended to
  std::optional<PowerCut> cut;
};

struct GuestEnd {
  int status = 0;            // ShellStatus
  bool marker_read = false;  // the console had the marker
  bool cut = false;          // QEMU still ran when it was killed at the marker
  bool timed_out = false;    // the limit of the cut passed
};

// Runs QEMU until it has ended and its console is closed. The console goes to
// the standard output and to the log as it comes, a NUL in it as a '?': what
// reads the log would else lose the rest of the line.
absl::StatusOr<GuestEnd> RunGuest(const GuestCommand &command);

}  // namespace dcfs

#endif  // TEST_QEMU_RUN_QEMU_GUEST_H_
