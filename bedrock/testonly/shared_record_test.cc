// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof tried: the parser of Abseil's numbers is most of it.
#include "bedrock/testonly/shared_record.h"

#include <cstdint>
#include <string>
#include <string_view>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_replace.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/shared_trace.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::StatusIs;
using ::testing::HasSubstr;

// Two bytes of a block that are used alike, and one each of malloc's and of
// neither.
SharedRecord Example() {
  constexpr uint64_t kAddress = 0x4a5b00;
  constexpr uint64_t kSize = 24;
  constexpr uint64_t kCall = 0x1f;
  constexpr uint64_t kOffset = 15;
  constexpr uint64_t kAccesses = 3;
  ByteUse reads = {.places = {kCall, kAddress}, .is_read = true};
  ByteUse writes = {.places = {kCall}, .is_written = true};
  ByteUse both = {.places = {kCall}, .is_read = true, .is_written = true};
  SharedByte byte = {
      .block = 0, .offset = kOffset, .first = reads, .second = writes};
  SharedByte next = byte;
  ++next.offset;
  return {.pair = "getattr+lookup",
          .orders = {
              SharedBytes{.blocks = {{.address = kAddress,
                                      .size = kSize,
                                      .stack = {kCall, kAddress}}},
                          .bytes = {byte,
                                    next,
                                    {.is_mallocs = true,
                                     .offset = kAddress,
                                     .first = both,
                                     .second = reads},
                                    {.offset = kAddress + 1,
                                     .first = both,
                                     .second = reads}},
                          .first_accesses = kAccesses,
                          .second_accesses = kAccesses + 1,
                          .blocks_given = kAccesses + 2},
              SharedBytes{.first_accesses = kAccesses, .second_accesses = 1}}};
}

constexpr std::string_view kText =
    "shared_memory: pair getattr+lookup\n"
    "shared_memory: order 3 4 5\n"
    "shared_memory: block 4a5b00 24 1f,4a5b00\n"
    "shared_memory: bytes 2 0 f r:1f,4a5b00 w:1f\n"
    "shared_memory: bytes 1 malloc 4a5b00 rw:1f r:1f,4a5b00\n"
    "shared_memory: bytes 1 none 4a5b01 rw:1f r:1f,4a5b00\n"
    "shared_memory: order 3 1 0\n"
    "shared_memory: end 7\n";

TEST(SharedRecordTest, SaysWhoUsesWhatAndReadsItAmongOtherLines) {
  EXPECT_EQ(RenderSharedRecord(Example()), kText);
  std::string console = absl::StrCat(
      "[    0.1] Linux\r\n", absl::StrReplaceAll(kText, {{"\n", "\r\nx\r\n"}}));
  ASSERT_OK_AND_ASSIGN(SharedRecord read, ParseSharedRecord(console));
  EXPECT_EQ(read.pair, "getattr+lookup");
  EXPECT_EQ(RenderSharedRecord(read), kText);
}

TEST(SharedRecordTest, RefusesAPartAndALineThatIsBroken) {
  // Without the end, and without a line before it.
  for (std::string_view gone :
       {"shared_memory: end 7\n",
        "shared_memory: bytes 2 0 f r:1f,4a5b00 w:1f\n"}) {
    EXPECT_THAT(ParseSharedRecord(absl::StrReplaceAll(kText, {{gone, ""}})),
                StatusIs(absl::StatusCode::kInternal));
  }
  // A line that another one came into, and a block that there is not.
  for (std::string_view broken : {"2 0 f r:1f,4a[ 7.1] x", "2 1 f r:1f w:1f"}) {
    EXPECT_THAT(ParseSharedRecord(absl::StrReplaceAll(
                    kText, {{"2 0 f r:1f,4a5b00 w:1f", broken}})),
                StatusIs(absl::StatusCode::kInternal, HasSubstr(broken)));
  }
}

}  // namespace
}  // namespace bedrock
