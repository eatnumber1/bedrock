// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Bytes the kernel writes through a call MemorySanitizer does not intercept
// are initialised for it only if the syscall layer says so (bedrock/msan.h).
// Under --config=msan the test reads what the kernel wrote in a branch, so
// a missing annotation is a report and a failed test; in every other build
// the tests check the same results.
#include <bits/types/struct_iovec.h>
#include <fcntl.h>

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status_matchers.h"
#include "bedrock/dirents.h"
#include "bedrock/syscalls.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::testing::Contains;
using ::testing::HasSubstr;

constexpr size_t kBufferSize = 4096;
constexpr size_t kRecordAlignment = 8;

TEST(KernelWrittenTest, Getdents64FillsTheRecordsItReturns) {
  auto dir = syscalls::open("/proc/self", O_RDONLY | O_DIRECTORY);
  ASSERT_THAT(dir, IsOk());
  alignas(kRecordAlignment) char buffer[kBufferSize];
  auto nb = syscalls::getdents64(*dir, buffer, sizeof(buffer));
  ASSERT_THAT(nb, IsOk());
  ASSERT_GT(*nb, 0);
  std::vector<std::string> names;
  // The walk branches on every record's length and on its name's bytes.
  ASSERT_THAT(ForEachDirentName(
                  std::span<const char>(buffer).first(static_cast<size_t>(*nb)),
                  [&](std::string_view name) { names.emplace_back(name); }),
              IsOk());
  EXPECT_THAT(names, Contains("status"));
}

// Of two buffers, the second is filled in part.
//
// No proof, and none tried: the claim is what the runtime of MemorySanitizer
// has recorded, and the code that a proof reads has no sanitizer in it.
TEST(KernelWrittenTest, Preadv2FillsWhatItReturns) {
  constexpr std::string_view kStart = "Name:\t";
  auto file = syscalls::open("/proc/self/status", O_RDONLY);
  ASSERT_THAT(file, IsOk());
  char start[kStart.size()];
  char rest[2 * kBufferSize];
  struct iovec parts[] = {
      {.iov_base = start, .iov_len = sizeof(start)},
      {.iov_base = rest, .iov_len = sizeof(rest)},
  };
  auto nb = syscalls::preadv2(*file, parts, 0, 0);
  ASSERT_THAT(nb, IsOk());
  ASSERT_GT(*nb, sizeof(start));
  EXPECT_EQ(std::string_view(start, sizeof(start)), kStart);
  EXPECT_THAT(std::string_view(rest, *nb - sizeof(start)), HasSubstr("Pid:"));
}

}  // namespace
}  // namespace bedrock
