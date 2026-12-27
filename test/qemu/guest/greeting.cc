// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The program of the tests of `programs` (qemu_cc_test.bzl,
// guest_initramfs.bzl): it prints the name that it was started by.
#include <string_view>

#include "absl/strings/str_format.h"

int main(int /*argc*/, char *argv[]) {
  std::string_view name = *argv;
  absl::PrintF("hello from %s\n", name.substr(name.rfind('/') + 1));
  return 0;
}
