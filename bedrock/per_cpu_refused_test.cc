// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// That clang refuses each wrong use of a PerCpu, and no right one. The uses are
// in tools/warnings/testonly/per_cpu_refused.cc, each below a comment with the
// text that clang has for it.
//
// No proof tried: this is of clang.
#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/base/nullability.h"
#include "bedrock/span_of.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "re2/re2.h"
#include "tools/style/test_arguments.h"
#include "tools/style/tidy_output.h"

namespace bedrock {
namespace {

using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::Matcher;
using ::testing::Not;
using ::testing::Pair;
using ::testing::UnorderedElementsAreArray;

constexpr std::string_view kUses = "/per_cpu_refused.cc";

// By the line of the use.
using Refusal = std::pair<int, std::string>;

std::vector<Matcher<Refusal>> Wanted(std::string_view source) {
  std::vector<Matcher<Refusal>> wanted;
  std::vector<std::string> texts;
  int line = 0;
  std::string text;
  while (RE2::Consume(&source, "(.*)\n", &text)) {
    ++line;
    std::string refusal;
    if (RE2::FullMatch(text, " *// refused: (.*)", &refusal)) {
      texts.push_back(std::move(refusal));
      continue;
    }
    for (const std::string &each : texts) {
      wanted.push_back(Pair(line, HasSubstr(each)));
    }
    texts.clear();
  }
  return wanted;
}

// Of the uses alone, and only what clang itself says.
std::vector<Refusal> Found(std::string_view output) {
  std::vector<Refusal> found;
  for (dcfs::StyleFinding &finding : dcfs::ParseTidyOutput(output).findings) {
    if (!finding.rule.starts_with("clang-diagnostic-") ||
        !finding.file.ends_with(kUses)) {
      continue;
    }
    found.emplace_back(finding.line, std::move(finding.message));
  }
  return found;
}

TEST(PerCpuRefusedTest, ClangRefusesEachWrongUseAndNoRightOne) {
  ASSERT_OK_AND_ASSIGN(std::string source, dcfs::ArgumentText(kUses));
  ASSERT_OK_AND_ASSIGN(std::string output, dcfs::ArgumentText(".tidy.txt"));
  std::vector<Matcher<Refusal>> wanted = Wanted(source);
  ASSERT_THAT(wanted, Not(IsEmpty()));
  EXPECT_THAT(Found(output), UnorderedElementsAreArray(wanted));
}

}  // namespace
}  // namespace bedrock

// The standard library throws only on allocation failure, which this test does
// not handle.
// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc can escape.
int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  ::testing::InitGoogleMock(&argc, argv);
  std::span<char *> arguments =
      bedrock::SpanOf(argv, static_cast<size_t>(argc));
  dcfs::SetTestArguments({arguments.begin() + 1, arguments.end()});
  return RUN_ALL_TESTS();
}
