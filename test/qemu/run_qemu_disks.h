// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef TEST_QEMU_RUN_QEMU_DISKS_H_
#define TEST_QEMU_RUN_QEMU_DISKS_H_

// The disks of a guest: the images that run_qemu makes for it, the QEMU
// arguments that attach them and the words that tell the guest of them.
#include <string>
#include <vector>

#include "absl/status/statusor.h"
#include "test/qemu/run_qemu_host.h"
#include "test/qemu/run_qemu_options.h"

namespace dcfs {

struct GuestDisks {
  std::vector<std::string> arguments;
  // For the guest's kernel command line, each with a space before it, by who
  // reads them: a root file system, the disks in the guest's RAM, the disk for
  // the guest's files, and the one for its coverage profiles.
  std::string root_words;
  std::string ram_words;
  std::string out_words;
  std::string coverage_words;
  // The image that the guest leaves its coverage profiles on, if it is asked
  // for them.
  std::string coverage_image;
};

// Makes the disks of `options`. Notes what an audit of the run needs in `log`;
// `directory` is where the images go that no other boot reads.
absl::StatusOr<GuestDisks> MakeGuestDisks(const RunQemuHost &host,
                                          const RunQemuOptions &options,
                                          const std::string &directory,
                                          const std::string &log);

}  // namespace dcfs

#endif  // TEST_QEMU_RUN_QEMU_DISKS_H_
