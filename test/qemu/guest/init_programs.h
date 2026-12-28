// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef TEST_QEMU_GUEST_INIT_PROGRAMS_H_
#define TEST_QEMU_GUEST_INIT_PROGRAMS_H_

// The programs of the test, as guest/init knows them from the file /programs of
// the initramfs (guest_image.cc writes it), and their installation in the root
// of a guest with a Debian userland.

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "test/qemu/guest/init_tools.h"

namespace dcfs {

// Where InstallPrograms puts the programs, below the root it is given.
inline constexpr std::string_view kInstalledPrograms = "/usr/local/bin";

struct TestPrograms {
  std::vector<std::string> programs;  // names in /bin
  // Names a program is started by too: a path of the image (sbin/mount.NAME)
  // and the program.
  std::vector<std::pair<std::string, std::string>> links;

  // Every name a program is started by: the programs' and the links'.
  std::vector<std::string> Names() const;
};

// Makes `path` a symlink to `target`, whatever was there.
absl::Status ReplaceLink(std::string_view target, const std::string &path);

absl::StatusOr<TestPrograms> ParsePrograms(std::string_view text);

// The script that runs `program` of /usr/local/bin under the name `name`
// through the loader `loader` of /opt/dcfs-libs, with the libraries there.
std::string LoaderScript(std::string_view loader, std::string_view name,
                         std::string_view program);

// Installs the programs of the test, and those that a guest runs itself
// (testutil, kernel_oops and others), in ROOT/usr/local/bin with their links,
// and /tests in ROOT/tests. A link of /sbin is in ROOT/sbin too, where mount(8)
// looks for its helpers. An error, most often a file system with no room, ends
// the guest here rather than later with half a file.
//
// `sanitized`: the programs are linked dynamically, with the loader and the
// libraries of the initramfs. Those of ROOT may be older, and replacing them
// breaks ROOT's own programs (the loader and the libc.so.6 it loads share
// symbols that carry no promise across versions, GLIBC_PRIVATE). So the
// programs get copies of their own at /opt/dcfs-libs, and a LoaderScript each.
absl::Status InstallPrograms(const InitTools &tools,
                             const TestPrograms &programs,
                             const std::string &root, bool sanitized);

}  // namespace dcfs

#endif  // TEST_QEMU_GUEST_INIT_PROGRAMS_H_
