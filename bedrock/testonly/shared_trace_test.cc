// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof tried: the log is valgrind's.
#include "bedrock/testonly/shared_trace.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::StatusIs;
using ::testing::AllOf;
using ::testing::ElementsAre;
using ::testing::Eq;
using ::testing::Field;
using ::testing::HasSubstr;
using ::testing::Optional;

// A request that runs enough instructions, the last at `place`, and then does
// `accesses`.
std::string Request(std::string_view begin, std::string_view place,
                    std::string_view accesses) {
  std::string log = absl::StrCat("**7** ", begin, "\n");
  // chosen: more than what counts as none.
  constexpr int kInstructions = 300;
  for (int i = 0; i < kInstructions; ++i) {
    absl::StrAppend(&log, "I  ", place, ",4\n");
  }
  return absl::StrCat(log, accesses, "**7** ", kRequestEnd, "\n");
}

absl::StatusOr<SharedBytes> SharedIn(std::string_view log) {
  SharedTrace trace;
  for (std::string_view line : absl::StrSplit(log, '\n')) trace.Read(line);
  return std::move(trace).Shared();
}

TEST(SharedTraceTest, FindsWhatOneWritesAndTheOtherUses) {
  ASSERT_OK_AND_ASSIGN(
      SharedBytes shared,
      SharedIn(absl::StrCat(
          "==7== Lackey, an example\n", "**7** ", kBlockGiven, " 3000 10\n",
          // One that nobody uses.
          "**7** ", kBlockGiven, " 4000 10\n",
          "==7==    at 0x1001: malloc (a.cc:1)\n", "==7==    by 0x2001: ???\n",
          "I  00003000,4\n",
          // Not within a request.
          " S 00005000,1\n",
          // Both read 4000 and write their own. The second writes 4008.
          Request(kFirstRequest, "00000100",
                  " L 00004000,1\n L 00004008,2\n S 00006000,1\n"
                  " S 00005000,1\n"),
          Request(kSecondRequest, "00000200",
                  " L 00004000,1\n M 00004009,1\n S 00006001,1\n"))));
  EXPECT_THAT(shared.blocks, ElementsAre(Field(&HeapBlock::stack,
                                               ElementsAre(0x1000, 0x2000))));
  EXPECT_THAT(shared.bytes,
              ElementsAre(AllOf(
                  Field(&SharedByte::block, Optional(Eq(0))),
                  Field(&SharedByte::offset, 9),
                  Field(&SharedByte::first,
                        ByteUse{.places = {0x100}, .is_read = true}),
                  Field(&SharedByte::second, ByteUse{.places = {0x200},
                                                     .is_read = true,
                                                     .is_written = true}))));
  EXPECT_EQ(shared.first_accesses, 4U);
  EXPECT_EQ(shared.second_accesses, 3U);
  EXPECT_EQ(shared.blocks_given, 2U);
}

TEST(SharedTraceTest, TellsMallocsBytesFromThoseOfABlock) {
  ASSERT_OK_AND_ASSIGN(
      SharedBytes shared,
      SharedIn(absl::StrCat(
          "**7** ", kBlockGiven, " 4000 8\n",
          Request(kFirstRequest, "00000100",
                  absl::StrCat(" S 00004000,1\n S 00007000,1\n**7** ",
                               kBlockTaken, " 4000\n")),
          Request(kSecondRequest, "00000200",
                  absl::StrCat("**7** ", kBlockGiven,
                               " 4000 8\n S 00004000,1\n S 00007000,1\n")))));
  EXPECT_THAT(shared.bytes,
              ElementsAre(AllOf(Field(&SharedByte::block, Eq(std::nullopt)),
                                Field(&SharedByte::is_mallocs, true)),
                          AllOf(Field(&SharedByte::block, Eq(std::nullopt)),
                                Field(&SharedByte::is_mallocs, false),
                                Field(&SharedByte::offset, 0x7000))));
}

TEST(SharedTraceTest, RefusesARequestThatDidNothing) {
  EXPECT_THAT(SharedIn(Request(kFirstRequest, "00000100", "")),
              StatusIs(absl::StatusCode::kInternal, HasSubstr("the second 0")));
}

TEST(SharedTraceTest, RefusesALogWithoutTheMemoryOfARequest) {
  EXPECT_THAT(SharedIn(absl::StrCat(
                  Request(kFirstRequest, "00000100", " S 00004000,1\n"),
                  Request(kSecondRequest, "00000200", ""))),
              StatusIs(absl::StatusCode::kInternal, HasSubstr("no memory")));
}

TEST(SharedTraceTest, RefusesALogThatEndsWithinARequest) {
  std::string log =
      absl::StrCat(Request(kFirstRequest, "00000100", " S 00004000,1\n"),
                   Request(kSecondRequest, "00000200", " S 00004000,1\n"));
  log.resize(log.rfind("**7**"));
  EXPECT_THAT(SharedIn(log),
              StatusIs(absl::StatusCode::kInternal, HasSubstr("within")));
}

}  // namespace
}  // namespace bedrock
