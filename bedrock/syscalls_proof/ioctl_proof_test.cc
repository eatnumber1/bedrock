// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The requests of ioctl_requests.h that read what the kernel set: each has the
// room that the kernel may write, and says no more than that it set.
//
// Not covered: the other requests, whose answers nobody has described
// (MemoryOf in libc_guarantees.h).
//
// syscalls.h comes before ioctl_requests.h, which includes it: the proof has a
// mistake planted in each (planted in proved_test.bzl).
// clang-format off
#include "bedrock/syscalls.h"
// clang-format on
#include <linux/fs.h>

#include <array>
#include <cstdint>

#include "bedrock/ioctl_requests.h"  // IWYU pragma: keep
#include "bedrock/proof/proved_test.h"
#include "bedrock/syscalls_proof/expect.h"
#include "bedrock/syscalls_proof/libc_calls.h"

namespace bedrock {
namespace {

PROOF(IoctlProofTest, Answers) {
  AnyDescriptor fd("fd");

  uint32_t before = Any32("before");
  uint32_t version = before;
  auto status = syscalls::ioctl<FS_IOC_GETVERSION>(fd.get(), &version);
  uint64_t told = status.ok() ? g_libc.filled : before;
  EXPECT_EQ(uint64_t{version}, told);
  ExpectNumber(status, CallOf(Libc::kIoctl, fd.number, FS_IOC_GETVERSION));

  // A label is a text, also where the kernel writes no NUL after it.
  std::array<char, FSLABEL_MAX> label = {};
  auto before_label = static_cast<char>(Any32UpTo("before the label", 'z'));
  label.back() = before_label;
  auto labeled = syscalls::ioctl<FS_IOC_GETFSLABEL>(fd.get(), &label);
  char last = labeled.ok() ? '\0' : before_label;
  EXPECT_EQ(label.back(), last);
  SOMETIMES(labeled.ok());
  ExpectNumber(labeled, CallOf(Libc::kIoctl, fd.number, FS_IOC_GETFSLABEL));

  int flags = 0;
  auto flagged = syscalls::ioctl<FS_IOC_GETFLAGS>(fd.get(), &flags);
  SOMETIMES(flagged.ok());
  if (flagged.ok()) {
    EXPECT_EQ(uint64_t{static_cast<uint32_t>(flags)}, g_libc.filled);
  }
  ExpectNumber(flagged, CallOf(Libc::kIoctl, fd.number, FS_IOC_GETFLAGS));
  int wanted = AnyInt("wanted");
  ExpectNumber(syscalls::ioctl<FS_IOC_SETFLAGS>(fd.get(), &wanted),
               CallOf(Libc::kIoctl, fd.number, FS_IOC_SETFLAGS));
}

}  // namespace
}  // namespace bedrock
