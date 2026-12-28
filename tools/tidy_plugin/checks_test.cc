// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Runs the pinned clang-tidy with the plugin on small sources. That the lint
// loads it too is for //tools:style_matchers_test.
#include <string>
#include <string_view>
#include <vector>

#include "absl/container/flat_hash_map.h"
#include "absl/status/status_macros.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/environment.h"
#include "bedrock/ret_check.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/case_name.h"
#include "bedrock/whole_file.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "re2/re2.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOkAndHolds;
using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::UnorderedElementsAre;

// The names in the plugin's findings of `text`, the source `file`. A header
// beside it is <system.h>, of another project.
absl::StatusOr<std::vector<std::string>> Reported(
    std::string_view text, std::string_view file = "source.cc") {
  absl::flat_hash_map<std::string, std::string> environment;
  ASSIGN_OR_RETURN(environment, ReadEnvironment());
  std::string directory = testing::TempDir();
  std::string path = absl::StrCat(directory, "/", file);
  RETURN_IF_ERROR(WriteStringToFile(path, text));
  RETURN_IF_ERROR(WriteStringToFile(absl::StrCat(directory, "/system.h"),
                                    "#define THEIRS 1\n"
                                    "constexpr int kTheirs = 4096;\n"
                                    "#if 0\n"
                                    "#define THEIRS_ELSEWHERE 1\n"
                                    "#endif\n"));
  std::string program = environment["CLANG_TIDY"];
  std::vector<std::string> argv = {
      program,
      "--quiet",
      "--config={}",
      "--checks=-*,bedrock-*",
      "--header-filter=.*",
      absl::StrCat("--load=", environment["PLUGIN"]),
      path,
      "--",
      "-xc++",
      "-std=c++20",
      "-nostdinc",
      absl::StrCat("-isystem", directory),
      "-DGIVEN=4096"};
  ASSIGN_OR_RETURN(ProgramRun run, RunProgram(program, argv, Capture::kStdout));
  RET_CHECK_EQ(run.wait_status, 0) << run.output;
  std::vector<std::string> names;
  std::string_view rest = run.output;
  std::string name;
  while (RE2::FindAndConsume(&rest, R"(warning: [^'\n]*'(\w+)')", &name)) {
    names.push_back(name);
  }
  return names;
}

TEST(MacroDefinitionTest, EveryDefinitionIsReported) {
  EXPECT_THAT(Reported("#define ONE 1\n"
                       "#define EMPTY\n"
                       "#define JOIN(x, y) x##y\n"
                       "#undef ONE\n"
                       "// not #define COMMENT 1\n"),
              IsOkAndHolds(UnorderedElementsAre("ONE", "EMPTY", "JOIN")));
}

TEST(MacroDefinitionTest, ThoseOfABranchThatIsLeftOutAreReportedOnce) {
  EXPECT_THAT(
      Reported("#define HERE 1\n"
               "#if defined(__APPLE__)\n"
               "#define ELSEWHERE 1\n"
               "#elif defined(_WIN32)\n"
               "#  define INDENTED(x) #x  // not #define COMMENT\n"
               "#endif\n"),
      IsOkAndHolds(UnorderedElementsAre("HERE", "ELSEWHERE", "INDENTED")));
}

TEST(MacroDefinitionTest, AHeaderGuardIsNone) {
  EXPECT_THAT(Reported("#ifndef SOURCE_H_\n"
                       "#define SOURCE_H_\n"
                       "int a;\n"
                       "#endif  // SOURCE_H_\n",
                       "source.h"),
              IsOkAndHolds(IsEmpty()));
  // It still guards the whole file.
  EXPECT_THAT(Reported("#ifndef SOURCE_H_\n"
                       "int a;\n"
                       "#define SOURCE_H_\n"
                       "#endif\n",
                       "source.h"),
              IsOkAndHolds(IsEmpty()));
  // The guard of nothing: the file goes on after it.
  EXPECT_THAT(Reported("#ifndef SOURCE_H_\n"
                       "#define SOURCE_H_\n"
                       "#endif\n"
                       "int a;\n",
                       "source.h"),
              IsOkAndHolds(ElementsAre("SOURCE_H_")));
}

TEST(MacroDefinitionTest, WhatOnlyLooksLikeAHeaderGuardIsReported) {
  for (std::string_view text : {
           // It has a value.
           "#ifndef SOURCE_H_\n#define SOURCE_H_ 4096\n#endif\n",
           // It is not first in the file.
           "int a;\n#ifndef SOURCE_H_\n#define SOURCE_H_\n#endif\n",
           // The #ifndef is of another name.
           "#ifndef OTHER_H_\n#define SOURCE_H_\n#endif\n",
           // There is no #ifndef.
           "#define SOURCE_H_\nint a;\n",
       }) {
    EXPECT_THAT(Reported(text, "source.h"),
                IsOkAndHolds(ElementsAre("SOURCE_H_")))
        << text;
  }
}

class AcceptedDefinitionTest
    : public testing::TestWithParam<NamedInput<std::string_view>> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(AcceptedDefinitionTest, IsNotReported) {
  EXPECT_THAT(Reported(GetParam().input), IsOkAndHolds(IsEmpty()));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Cases, AcceptedDefinitionTest,
    testing::Values(
        NamedInput<std::string_view>{"AnotherProjectsAreNotReported",
                                     "#include <system.h>\n"
                                     "int a = THEIRS + GIVEN + kTheirs;\n"},
        NamedInput<std::string_view>{
            "ACommentAboveOrBesideItExplainsIt",
            "// The size of a page.\n"
            "constexpr int kAbove = 4096;\n"
            "constexpr int kBeside = 4096;  // the size of a page\n"
            "constexpr int kBesideTheEnd =\n"
            "    4096;  // the size of a page\n"
            "/* The size\n"
            " * of a page. */\n"
            "constexpr int kBlock = 4096;\n"
            "/* the size */ constexpr int kAfterIt = 4096;\n"},
        NamedInput<std::string_view>{"WhatHasNoNumberOfItsOwnNeedsNone",
                                     "constexpr int kPlain = 2;\n"
                                     "constexpr int kNamedElsewhere = GIVEN;\n"
                                     "constexpr char kText[] = \"4096\";\n"
                                     "int variable = 4096;\n"
                                     "int F(const int parameter = 4096);\n"}),
    CaseName());

TEST(ConstantCommentTest, ANumberWithNoCommentIsReportedOnce) {
  EXPECT_THAT(Reported("constexpr int kBare = 4096;\n"
                       "const int kSum = 4096 + 512;\n"
                       "int F(double x) {\n"
                       "  constexpr double kHalf = 0.5;\n"
                       "  return static_cast<int>(kHalf * x);\n"
                       "}\n"),
              IsOkAndHolds(ElementsAre("kBare", "kSum", "kHalf")));
}

TEST(ConstantCommentTest, ACommentOfSomethingElseDoesNot) {
  EXPECT_THAT(
      Reported("// Not above it, but for a blank line.\n"
               "\n"
               "constexpr int kApart = 4096;\n"
               "// NOLINTNEXTLINE(misc-no-such-check)\n"
               "constexpr int kNolint = 4096;\n"
               "constexpr int kExplained = 4096;  // the size of a page\n"
               "constexpr int kAfterOne = 4096;\n"
               "constexpr int kAtLength = 4096;  // the size of a page\n"
               "                                 // on x86-64\n"
               "constexpr int kAfterTwo = 4096;\n"
               "/* the size */ constexpr int kBehind = 4096;\n"
               "constexpr int kAfterBehind = 4096;\n"),
      IsOkAndHolds(ElementsAre("kApart", "kNolint", "kAfterOne", "kAfterTwo",
                               "kAfterBehind")));
}

TEST(ConstantCommentTest, ATestMakesUpItsNumbers) {
  EXPECT_THAT(Reported("constexpr int kMadeUp = 4711;\n", "source_test.cc"),
              IsOkAndHolds(IsEmpty()));
}

}  // namespace
}  // namespace bedrock
