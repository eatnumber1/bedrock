// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// ASan checks the buffer of an ioctl(2) only with handle_ioctl=1, which is off
// by default: without it a buffer that the kernel writes past is not reported.
// A guest's option is from guest/init_main.cc and a host test's from .bazelrc,
// so this is built both ways: into sanitizer_trap_test and into
// asan_ioctl_host_test (BUILD.bazel). No test outside --config=asan.
#include <asm-generic/ioctls.h>
#include <fcntl.h>

#include <memory>

#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/fd.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

// The other sanitizers, which sanitizer_trap_test is also built with, do not
// look at an ioctl's buffer.
#ifdef ADDRESS_SANITIZER

namespace bedrock {
namespace {

using ::absl_testing::IsOk;

// FIONREAD of a regular file writes an int in every kernel and file system.
// No proof: none tried, as the claim is of what ASan's runtime and the kernel
// do while the program runs; no prover here models either.
TEST(AsanIoctlTest, ReportsABufferTooSmallForWhatTheKernelWrites) {
  absl::StatusOr<FileDescriptor> file =
      BackingOpenat(DirFd::kCwd, "/proc/self/exe", O_RDONLY);
  ASSERT_THAT(file, IsOk());
  // gtest's EXPECT_DEATH expands to an unbraced if.
  // NOLINTNEXTLINE(readability-inconsistent-ifelse-braces)
  EXPECT_DEATH(
      {
        auto buffer = std::make_unique<char[]>(sizeof(int) - 1);
        EXPECT_THAT(BackingIoctl(*file, FIONREAD, buffer.get()), IsOk());
      },
      "heap-buffer-overflow");
}

}  // namespace
}  // namespace bedrock

#endif  // ADDRESS_SANITIZER
