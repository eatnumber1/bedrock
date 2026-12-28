// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// How much a thread has computed, for a work_count_test (work_count_test.bzl).
#ifndef BEDROCK_TESTONLY_WORK_COUNT_H_
#define BEDROCK_TESTONLY_WORK_COUNT_H_

#include <cstdint>

namespace bedrock {

// How many blocks of code this thread has run: a block has no jump into it or
// out of it but at its ends. The same work takes the same number, unlike a
// time, but for hash tables, whose order depends on addresses: so compare it
// with a maximum. Most virtual machines can't count instructions. What libc and
// the C++ library do is not in it, such as the bytes that memcpy copies.
//
//   uint64_t before = BlocksRun();
//   io.Finish(0);  // One step of a coroutine.
//   EXPECT_THAT(BlocksRun() - before, Le(kMost));
uint64_t BlocksRun();

}  // namespace bedrock

#endif  // BEDROCK_TESTONLY_WORK_COUNT_H_
