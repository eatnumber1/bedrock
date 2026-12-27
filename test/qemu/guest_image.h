// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef TEST_QEMU_GUEST_IMAGE_H_
#define TEST_QEMU_GUEST_IMAGE_H_

// The initramfs of a guest, which the kernel unpacks as its root directory.

#include <string>
#include <utility>
#include <vector>

#include "absl/status/statusor.h"

namespace dcfs {

// What is in an image beside what every image has: the directories, busybox as
// sh, and the links by which glibc's programs find their loader. Paths in the
// image are relative to its root. Every file has mode 0755.
struct GuestImageParts {
  // A path in the image and what it is made of.
  using Placed = std::pair<std::string, std::string>;

  // The tree with the libraries of the programs we build: the toolchain's
  // sysroot, so that a guest runs the glibc that a program was linked against.
  std::string sysroot;
  std::vector<std::string> directories;
  std::vector<Placed> files;  // a path on this machine
  std::vector<Placed> texts;  // the contents
  // The programs of the test, as files: /programs lists them for guest/init.
  std::vector<Placed> programs;
  // More names of a program: its name, which has to be in /bin.
  std::vector<Placed> links;
  // A program of a Debian tree, at its path there, with the tree's libraries: a
  // path on this machine.
  std::vector<Placed> debian_programs;
};

// The newc archive, uncompressed. A program that is linked dynamically (those
// of the sanitizer builds) comes with its loader and its libraries.
absl::StatusOr<std::string> GuestImage(const GuestImageParts &parts);

}  // namespace dcfs

#endif  // TEST_QEMU_GUEST_IMAGE_H_
