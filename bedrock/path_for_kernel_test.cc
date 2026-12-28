// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/path_for_kernel.h"

#include <fcntl.h>
#include <linux/fs.h>
#include <linux/limits.h>
#include <linux/stat.h>

#include <cerrno>
#include <cstddef>
#include <string>
#include <vector>

#include "absl/status/status.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/fd.h"
#include "bedrock/status.h"
#include "bedrock/syscalls.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::testing::Each;

// No proof tried: it is the kernel that refuses, and crux has none. A shorter
// cut would name the current directory.
TEST(PathForKernelTest, TheKernelRefusesWhatIsLeftOfALongPath) {
  std::string longer;
  while (longer.size() < size_t{2} * PATH_MAX) longer += "./";
  for (const std::string &path : {longer, PathForKernel(longer)}) {
    std::vector<int> errors;
    auto add = [&](const absl::Status &status) {
      errors.push_back(StatusToErrno(status));
    };
    DirFd here = DirFd::kCwd;
    add(syscalls::open(path, O_RDONLY).status());
    add(BackingOpenat(here, path).status());
    add(syscalls::openat2(here, path, O_RDONLY, 0).status());
    add(BackingStatx(here, path, 0, STATX_TYPE).status());
    add(BackingLinkat(here, path, here, "new", 0));
    add(BackingLinkat(here, ".", here, path, 0));
    add(BackingSymlinkat(path, here, "new"));
    add(BackingSymlinkat("target", here, path));
    add(BackingRenameat2(here, path, here, "new", RENAME_NOREPLACE));
    add(BackingRenameat2(here, "old", here, path, RENAME_NOREPLACE));
    add(BackingUnlinkat(here, path, 0));
    EXPECT_THAT(errors, Each(ENAMETOOLONG));
  }
}

}  // namespace
}  // namespace bedrock
