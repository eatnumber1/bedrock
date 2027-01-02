// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/warning_checks.h"

#include <string>
#include <string_view>
#include <vector>

#include "absl/strings/str_cat.h"
#include "bedrock/testonly/case_name.h"
#include "checks/source_tree.h"
#include "checks/tree_refusal.h"
#include "gmock/gmock.h"
#include "groundrules/refusal.h"
#include "groundrules/refusal_testonly.h"
#include "gtest/gtest.h"

namespace groundrules {
namespace {

using ::testing::AllOf;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::SizeIs;
using ::testing::StartsWith;

std::vector<std::string> Suppressions(std::string_view rows,
                                      SourceTree::Files files) {
  files["tools/warning_suppressions.txt"] = rows;
  std::vector<Refusal> refusals;
  for (const TreeRefusal &refusal : WarningSuppressions(SourceTree(files))) {
    refusals.push_back(refusal.refusal);
  }
  return TextsOfRealRules(refusals);
}

TEST(WarningSuppressions, RefusesAPragmaInOurCode) {
  for (std::string_view line :
       {R"(#pragma clang diagnostic ignored "-Wfoo")",
        "  #  pragma GCC diagnostic push", "#pragma GCC system_header",
        "#pragma clang system_header",
        R"(#define QUIET _Pragma("clang diagnostic push"))",
        R"(_Pragma ( "GCC diagnostic ignored \"-Wx\""))"}) {
    EXPECT_THAT(
        Suppressions("", {{"dcfs/a.cc", absl::StrCat("int x;\n", line)}}),
        ElementsAre(AllOf(StartsWith("dcfs/a.cc:2: silences a warning"),
                          HasSubstr("tools/warning_suppressions.txt"))))
        << line;
  }
  EXPECT_THAT(Suppressions("", {{"dcfs/a.c", "#pragma GCC system_header\n"}}),
              SizeIs(1));
}

struct SourceWithoutSuppression {
  std::string_view name;
  std::string path;
  std::string text;
};

class NoWarningSuppression
    : public testing::TestWithParam<SourceWithoutSuppression> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(NoWarningSuppression, IsNotReported) {
  EXPECT_THAT(Suppressions("", {{GetParam().path, GetParam().text}}),
              IsEmpty());
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Cases, NoWarningSuppression,
    testing::Values(
        SourceWithoutSuppression{"PassesOverAPragmaThatIsNoCode", "dcfs/a.cc",
                                 R"("#pragma clang diagnostic ignored \"-Wx\"\n"
// #pragma GCC diagnostic ignored "-Wx"
// _Pragma("GCC diagnostic push")
)"},
        SourceWithoutSuppression{"PassesOverCommentsAndOtherFlags",
                                 "dcfs/BUILD.bazel", R"(# -Wno-foo goes away
copts = ["-Werror", "-Wall", "-wrapv", "x-w"],
x = 1  # -w means off
)"}),
    bedrock::CaseName());

TEST(WarningSuppressions, RefusesAFlagInABuildFile) {
  EXPECT_THAT(
      Suppressions("", {{"dcfs/BUILD.bazel", R"(copts = ["-Wno-foo"],)"},
                        {"tools/x.bzl", R"("-w",)"}}),
      ElementsAre(StartsWith("dcfs/BUILD.bazel:1: "),
                  StartsWith("tools/x.bzl:1: ")));
  for (std::string_view line :
       {"build --copt=-Wno-foo", "build --per_file_copt=.*,-external/.*@-w"}) {
    EXPECT_THAT(Suppressions("", {{".bazelrc", std::string(line)}}),
                ElementsAre(StartsWith(".bazelrc:1: ")))
        << line;
  }
}

// No proof, and none tried: the claim is about the names of files.
TEST(WarningSuppressions, ReadsEachFileOfFlagsButTheCopyOfBedrocks) {
  EXPECT_THAT(
      Suppressions("", {{"BUILD.bazel", "\nshared_files(\n"},
                        {"bedrock.bazelrc", "build --copt=-Wno-foo"},
                        {"own.bazelrc", "build --copt=-Wno-foo"},
                        {"shared/bedrock.bazelrc", "build --copt=-Wno-foo"}}),
      ElementsAre(StartsWith("own.bazelrc:1: "),
                  StartsWith("shared/bedrock.bazelrc:1: ")));
}

// Without shared_files() no test compares the copy, and bedrock's own root has
// none.
// No proof, and none tried: the claim is about the names of files.
TEST(WarningSuppressions, ReadsACopyOfBedrocksThatNoTestCompares) {
  std::string flag = "build --copt=-Wno-foo";
  EXPECT_THAT(Suppressions("", {{"bedrock.bazelrc", flag}}),
              ElementsAre(StartsWith("bedrock.bazelrc:1: ")));
  EXPECT_THAT(Suppressions("", {{"BUILD.bazel", "\nshared_files(\n"},
                                {"bedrock.bazelrc", flag},
                                {"groundrules/shared/bedrock.bazelrc", ""}}),
              ElementsAre(StartsWith("bedrock.bazelrc:1: ")));
}

TEST(WarningSuppressions, PassesOverCodeThatIsNotOurs) {
  EXPECT_THAT(
      Suppressions("",
                   {{"third_party/cthon04/BUILD.cthon04", R"(copts = ["-w"],)"},
                    {"third_party/x/BUILD.bazel", R"(copts = ["-Wno-foo"],)"},
                    {".bazelrc",
                     "build --per_file_copt=google_benchmark[+]/@-Wno-b\n"
                     "build --per_file_copt=[+]liburing/@-Wno-bar\n"}}),
      IsEmpty());
}

constexpr std::string_view kRow =
    "tools/BUILD.bazel | -Wno-foo | target t | why\n";

TEST(WarningSuppressions, TakesALineThatHasARow) {
  EXPECT_THAT(
      Suppressions(kRow, {{"tools/BUILD.bazel", R"(copts = ["-Wno-foo"],)"}}),
      IsEmpty());
  EXPECT_THAT(Suppressions("dcfs/a.cc | #pragma GCC system_header | f | why\n",
                           {{"dcfs/a.cc", " #pragma GCC system_header\n"}}),
              IsEmpty());
  std::string flag = R"(copts = ["-Wno-foo"],)";
  EXPECT_THAT(
      Suppressions(absl::StrCat("tools/x.bzl | -Wno-foo | f | why\n", kRow),
                   {{"tools/BUILD.bazel", flag}, {"tools/x.bzl", flag}}),
      IsEmpty());
}

TEST(WarningSuppressions, WantsARowForEachFlagOfALine) {
  for (std::string_view flags :
       {R"("-Wno-foo", "-Wno-bar")", R"("-w", "-Wno-foo")",
        R"("-Wno-foo", "-Wno-foo-too")", R"("-Wno-foo", "-Wno-foo")"}) {
    EXPECT_THAT(Suppressions(kRow, {{"tools/BUILD.bazel",
                                     absl::StrCat("copts = [", flags, "]")}}),
                ElementsAre(StartsWith("tools/BUILD.bazel:1: ")))
        << flags;
  }
}

TEST(WarningSuppressions, LetsARowAllowOneLine) {
  EXPECT_THAT(Suppressions(".bazelrc | -Wno-foo | one line | why\n",
                           {{".bazelrc",
                             "build --copt=-Wno-foo\ntest --copt=-Wno-foo\n"}}),
              ElementsAre(StartsWith(".bazelrc:2: ")));
}

TEST(WarningSuppressions, RefusesARowWithoutItsLine) {
  EXPECT_THAT(
      Suppressions(kRow, {{"tools/BUILD.bazel", "copts = [],\n"}}),
      ElementsAre(HasSubstr("has `-Wno-foo` (target t) for "
                            "tools/BUILD.bazel, where no line has it")));
  EXPECT_THAT(Suppressions(kRow, {}), SizeIs(1));
}

TEST(WarningSuppressions, WantsEachFieldOfARow) {
  for (std::string_view row : {"tools/BUILD.bazel | -Wno-foo | target t\n",
                               "tools/BUILD.bazel | -Wno-foo | target t |\n"}) {
    EXPECT_THAT(Suppressions(row, {}),
                ElementsAre(HasSubstr("has a row without its four fields")))
        << row;
  }
}

}  // namespace
}  // namespace groundrules
