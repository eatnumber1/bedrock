// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/unforked_memory.h"

#include <sys/types.h>

#include <cerrno>
#include <cstddef>
#include <span>
#include <utility>

#include "absl/status/status_matchers.h"
#include "bedrock/status.h"
#include "bedrock/syscalls.h"
#include "bedrock/syscalls_process.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/process.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::testing::Each;
using ::testing::Eq;
using ::testing::SizeIs;

// Whether anything is mapped at `start`, the start of a page (mincore(2)).
bool IsMapped(char &start) {
  unsigned char resident = 0;
  return StatusToErrno(syscalls::mincore(&start, 1, &resident)) != ENOMEM;
}

// What this code does is proved (syscalls_proof/unforked_memory_proof_test.cc).
// What a fork then does is the kernel's: no proof reads its code, and one over
// a stand-in for it would prove what the stand-in says.
TEST(UnforkedMemoryTest, AChildDoesNotHaveIt) {
  // chosen: a second page that is not whole.
  size_t size = syscalls::page_size() + 1;
  UnforkedMemory memory;
  ASSERT_OK_AND_ASSIGN(memory, UnforkedMemory::OfSize(size));
  std::span<char> bytes = memory.bytes();
  ASSERT_THAT(bytes, SizeIs(size));
  EXPECT_THAT(std::as_const(memory).bytes(), Each(Eq('\0')));
  bytes.back() = 'a';
  char &second_page = bytes[syscalls::page_size()];
  // Not fork(2): the thread that ThreadSanitizer's starts in the child may map
  // memory in the hole.
  ASSERT_OK_AND_ASSIGN(pid_t child, syscalls::clone3({}));
  if (child == 0) {
    syscalls::_exit(IsMapped(bytes.front()) || IsMapped(second_page) ? 1 : 0);
  }
  int ended = -1;
  ASSERT_THAT(syscalls::waitpid(child, &ended, 0), IsOkAndHolds(child));
  EXPECT_EQ(ended, 0) << DescribeWaitStatus(ended);
  EXPECT_EQ(bytes.back(), 'a');
}

// No proof tried: which mappings are refused is the kernel's to say
// (mm/util.c:__vm_enough_memory, Linux v6.18 and v7.3).
TEST(UnforkedMemoryTest, MayBeLargerThanTheMemoryOfTheMachine) {
  // chosen: 1 TiB, more than any machine that runs this has.
  constexpr size_t kSize = size_t{1} << 40;
  EXPECT_THAT(UnforkedMemory::OfSize(kSize).status(), IsOk());
}

}  // namespace
}  // namespace bedrock
