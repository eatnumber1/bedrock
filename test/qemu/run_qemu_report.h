// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef TEST_QEMU_RUN_QEMU_REPORT_H_
#define TEST_QEMU_RUN_QEMU_REPORT_H_

// What run_qemu reads from a guest's console.
#include <string>
#include <string_view>
#include <vector>

#include "absl/types/optional_ref.h"
#include "re2/re2.h"

namespace dcfs {

// A line of a kernel that oopsed, hit a BUG or a WARNING, or panicked, which
// fails a run whatever the test's own checks said. It starts a kernel message
// (after the console's timestamp, if any), so the same words in a test's output
// do not match: absl's own "WARNING: All log messages before ..." does not,
// since a kernel's says "WARNING: CPU:" (Linux to 6.18) or "WARNING: FILE:LINE
// at FUNC, CPU#N:" (from 6.19, kernel/panic.c __warn). The console shows only
// the worst; guest/init prints the rest at its end, as KERNEL-OOPS: lines.
inline constexpr char kKernelFailure[] =
    R"re(^KERNEL-OOPS:|(^|[] ])(BUG:|Oops[: ]|kernel[[:space:]]BUG[[:space:]]at|WARNING:[[:space:]](CPU:|([^[:space:]]+:[0-9]+[[:space:]])?at[[:space:]][^,]+,[[:space:]]CPU#[0-9]+:[[:space:]])|Call[[:space:]]Trace:|Kernel[[:space:]]panic))re";

// The lines of kKernelFailure that --expect-kernel-failure tolerates: an oops,
// or the one WARNING of btrfs's failed read of an inode (btrfs_destroy_inode at
// fs/btrfs/inode.c, with its "cut here" line).
inline constexpr char kKernelOopsOnly[] =
    R"re(BUG: (kernel NULL pointer dereference|unable to handle)|Oops[: ]|Call Trace:|general protection fault|WARNING: (CPU: [0-9]+ PID: [0-9]+ at fs/btrfs/inode.c:[0-9]+ |fs/btrfs/inode.c:[0-9]+ at )btrfs_destroy_inode|------------\[ cut here \]------------)re";

// The lines of a serial log.
class ConsoleLog {
 public:
  explicit ConsoleLog(std::string text);

  // The first line that `pattern` is in, and the last that starts with
  // `prefix`; nothing if there is none.
  absl::optional_ref<const std::string> First(const RE2 &pattern) const;
  absl::optional_ref<const std::string> LastWith(std::string_view prefix) const;
  // The first line that `pattern` is in and `other` is not.
  absl::optional_ref<const std::string> FirstWithout(const RE2 &pattern,
                                                     const RE2 &other) const;
  const std::vector<std::string> &lines() const { return lines_; }

 private:
  std::vector<std::string> lines_;
};

// The options for a pattern of a log's lines, which are bytes, not UTF-8.
RE2::Options LogPattern();

// Whether the guest printed a test's failure (of a check of guest/lib.sh or of
// gtest) or its exit line.
bool HasTestFailure(const ConsoleLog &log);

// What a test cost, which decides nothing: the CPU time of the processes that
// ran dcfs's code, the I/O of its disks and the daemon's own counts
// (guest/init's COST line and the COST-DAEMON lines; of each kind the last, as
// a second report prints them again).
struct CostReport {
  std::vector<std::string> lines;
  // The disks' counts are ?: the counters found no disk that the test names,
  // which is a failure of the measurement, not a count.
  bool disks_not_measured = false;
};
CostReport ReadCost(const ConsoleLog &log);

// The guest's memory by its MEM line, and what to warn of.
struct MemoryReport {
  std::string line;
  std::vector<std::string> warnings;
};
MemoryReport ReadMemory(const ConsoleLog &log, std::string_view mem);

}  // namespace dcfs

#endif  // TEST_QEMU_RUN_QEMU_REPORT_H_
