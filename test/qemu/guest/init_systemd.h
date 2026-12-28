// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef TEST_QEMU_GUEST_INIT_SYSTEMD_H_
#define TEST_QEMU_GUEST_INIT_SYSTEMD_H_

// A guest whose first process is the systemd of a released Debian cloud image:
// what guest/init writes into the image before systemd starts, and what the
// unit of the test then runs.

#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "test/qemu/environment.h"

namespace dcfs {

// The name that guest/init has among the programs of the image: the unit of the
// test runs it again there (RunUnderSystemd).
inline constexpr std::string_view kInitInImage = "guest_init";

// Makes the image whose root file system is at `root` a test guest:
//   - dcfs-test.service, a oneshot unit, runs kInitInImage with `arguments`
//     once the system is up, its output on the console, where the runner reads
//     the verdict;
//   - nobody can log in (the gettys are masked: this image's log root in on the
//     console without a password), and nothing waits for a network or a clock
//     that the guest lacks, or runs on a schedule of its own;
//   - at the first boot alone, a machine-id, without which systemd would prompt
//     on the console, and an empty /etc/fstab. A reboot keeps what the test
//     wrote there.
absl::Status InstallSystemdTest(const std::string &root,
                                const std::vector<std::string> &arguments);

// The unit: runs `arguments`[0], a script of /tests or the absolute path of a
// program of the image, gives the report that guest/init gives of other guests,
// and reboots. The other arguments are the names that the test's programs are
// started by, for the memory sampler. The reboot takes the test's mounts down
// as a real one does, so that the next boot sees a clean shutdown. A test that
// could not be run has failed, and the guest reboots all the same. `programs`
// is the directory of the programs of the image, and `memory_line` the memory
// sampler's file (init_report.h).
absl::Status RunUnderSystemd(const std::vector<std::string> &arguments,
                             Environment environment, std::string_view programs,
                             std::string_view memory_line);

}  // namespace dcfs

#endif  // TEST_QEMU_GUEST_INIT_SYSTEMD_H_
