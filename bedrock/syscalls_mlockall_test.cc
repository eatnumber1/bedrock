// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// The kernel wants a flag (mm/mlock.c:mlockall, Linux v6.18). Apart from the
// other system calls' tests, as the sanitizers put a mlockall(2) of their own
// in its place, which does nothing and succeeds.
// No proof: crux-llvm was tried (bedrock/syscalls_proof): it shows that each
// answer is told, and not what the kernel answers.
#include <sys/mman.h>

#include <cerrno>
#include <cstdlib>

#include "bedrock/status.h"
#include "bedrock/syscalls.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

TEST(MlockallTest, WantsAFlag) {
  EXPECT_EQ(StatusToErrno(syscalls::mlockall(0)), EINVAL);
  // In a process of its own, as it lasts as long as the process.
  // gtest's EXPECT_EXIT expands to an unbraced if.
  // NOLINTNEXTLINE(readability-inconsistent-ifelse-braces)
  EXPECT_EXIT(
      {
        bool is_locked = syscalls::mlockall(MCL_FUTURE).ok();
        // An exit that saves what a coverage run counted.
        // NOLINTNEXTLINE(concurrency-mt-unsafe): the child has one thread.
        std::exit(is_locked ? 0 : 1);
      },
      ::testing::ExitedWithCode(0), "");
}

}  // namespace
}  // namespace bedrock
