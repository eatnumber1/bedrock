// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef TEST_QEMU_GUEST_INIT_REPORT_H_
#define TEST_QEMU_GUEST_INIT_REPORT_H_

// What guest/init (guest/init_main.cc) waits on and reports around a test: the
// guest's memory, the kernel's log, the coverage profiles, and the guest's end.

#include <sys/types.h>

#include <string>
#include <string_view>
#include <vector>

#include "absl/status/statusor.h"
#include "bedrock/fd.h"
#include "test/qemu/guest/init_tools.h"

namespace dcfs {

// The sampler's file: in devtmpfs, no file system that a test uses.
inline constexpr std::string_view kMemoryLine = "/dev/memstat";
// Where a guest with a systemd image finds the counters to count reclaim from.
inline constexpr std::string_view kSystemdReclaimBase =
    "/dev/dcfs-reclaim-base";

// The guest's memory sampler (guest/mem_sampler_main.cc), which keeps the MEM
// line of the extremes so far in a file until it is stopped. Its fields:
// guest/mem_sampler.h, MemLine.
class MemorySampler {
 public:
  // Starts mem_sampler for `out`, with `args` after it ("--slow" before it).
  static absl::StatusOr<MemorySampler> Start(
      const InitTools &tools, std::string_view out, bool slow,
      const std::vector<std::string> &args);

  // Waits until the sampler has published a line, or has ended without one;
  // then reads the last line and stops the sampler, in that order. A test that
  // ends before the first sample still gets its line. Empty: there is none.
  std::string LastLine() const;

  // Stops the sampler, and waits for its end.
  void Stop() const;

 private:
  MemorySampler(pid_t pid, FileDescriptor announced, std::string out);

  pid_t pid_;
  FileDescriptor announced_;  // the sampler writes a line once OUT has one
  std::string out_;
};

// The kernel's counters of reclaim now, "SCANS SLABS", which the report counts
// from. "0 0" for a kernel that lacks one: the report names it.
std::string ReclaimBase(const InitTools &tools);

// The lines of the memory report for the sampler's last line: that line with
// the counters of reclaim since `base`, or, when they cannot be read, the line
// alone and a KERNEL-OOPS: line that says why. None for an empty `memory_line`,
// which the runner fails.
std::vector<std::string> MemoryLines(const InitTools &tools,
                                     std::string_view memory_line,
                                     std::string_view base);

// Prints the kernel's own failures (kernel_oops). One that fails has scanned
// nothing, which is a KERNEL-OOPS: line too, not a clean boot: that line, or
// empty.
std::string ScanKernelLog(const InitTools &tools);

// Prints what the kernel said of its own failures and of memory it ran out of.
// The console's loglevel hides these lines: without them a guest that lost a
// process to memory pressure would fail on some check that has nothing to do
// with it.
void SayKernelFailures(const InitTools &tools);

// Stops every process of `programs` and testutil, waits for their ends, and
// writes `directory`, where they leave their profiles, to `disk` as a tar.
void DumpProfiles(const InitTools &tools,
                  const std::vector<std::string> &programs,
                  const std::string &directory, const std::string &disk);

// Waits until the kernel has made the node `path` of a disk's partition.
void AwaitNode(const InitTools &tools, const std::string &path);

// Ends the guest: the flight recorder stopped (it sends its last pages, then
// syncs), the console drained, then `reboot -f`, or DCFS_REBOOT's program.
void Finish(const InitTools &tools);

}  // namespace dcfs

#endif  // TEST_QEMU_GUEST_INIT_REPORT_H_
