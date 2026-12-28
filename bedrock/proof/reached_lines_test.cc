// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// Which lines a proof runs, by the whole of reached_lines (crux.bzl).
// No proof, and none tried: what is tested is what crux-llvm itself says of a
// program.
#include <string>
#include <string_view>

#include "absl/status/status_matchers.h"
#include "absl/strings/ascii.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "bedrock/environment.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOkAndHolds;
using ::testing::AllOf;
using ::testing::HasSubstr;
using ::testing::Not;

// Of the program's own lines, by their text.
class LinesOfAProofTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_OK_AND_ASSIGN(auto environment, ReadEnvironment());
    ASSERT_OK_AND_ASSIGN(report_, ReadFileToString(environment["REPORT"]));
    ASSERT_OK_AND_ASSIGN(source_, ReadFileToString(environment["SOURCE"]));
  }

  // What is said of the line that begins with `text`.
  std::string Said(std::string_view text) const {
    int number = 0;
    for (std::string_view line : absl::StrSplit(source_, '\n')) {
      ++number;
      if (absl::StripLeadingAsciiWhitespace(line).starts_with(text)) break;
    }
    std::string place =
        absl::StrCat(" bedrock/proof/proof_only/reached_harness.cc:", number);
    for (std::string_view line : absl::StrSplit(report_, '\n')) {
      if (line.ends_with(place)) {
        return std::string(line.substr(0, line.size() - place.size()));
      }
    }
    return "nothing";
  }

 private:
  std::string report_;
  std::string source_;
};

TEST_F(LinesOfAProofTest, ALineIsReachedIfAnAllowedInputGetsThere) {
  EXPECT_EQ(Said("Three();"), "reached");
  EXPECT_EQ(Said("Two();"), "reached");  // before an end that is none of main's
  EXPECT_EQ(Said("Negative();"), "missed");
  EXPECT_EQ(Said("Nine();"), "missed");
  // A line without code.
  EXPECT_EQ(Said("volatile int64_t g_seen"), "nothing");
  EXPECT_EQ(Said("case kSmall:"), "nothing");
  // The reports of several proofs, joined: what one proof alone reaches is all
  // that is reached.
  ASSERT_OK_AND_ASSIGN(auto environment, ReadEnvironment());
  EXPECT_THAT(ReadFileToString(environment["REACHED"]),
              IsOkAndHolds(AllOf(HasSubstr("reached bedrock/proof/proof_only/"),
                                 Not(HasSubstr("missed")))));
}

TEST_F(LinesOfAProofTest, AnInputThatIsExcludedAfterTheLineDoesNotCount) {
  EXPECT_EQ(Said("if (value == kFive) Five();"), "reached");
  EXPECT_EQ(Said("[[gnu::noinline]] void Five()"), "missed");
  EXPECT_EQ(Said("Four();"), "missed");
}

TEST_F(LinesOfAProofTest, SoIsALineThatWasInlinedAndTheCallOfIt) {
  EXPECT_EQ(Said("[[gnu::always_inline]]"), "reached");
  EXPECT_EQ(Said("if (value > kLimit)"), "reached");
}

// The check before it holds for one value alone: the run goes on with all.
TEST_F(LinesOfAProofTest, AChecksOwnLineAndTheLinesAfterItAreReached) {
  EXPECT_EQ(Said("g_seen = value;"), "reached");
}

}  // namespace
}  // namespace bedrock
