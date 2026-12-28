// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/comment_names.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>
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

constexpr std::string_view kOutside = "tools/comment_names_outside.txt";

// The list of the check, with no entry, and `files`.
SourceTree Tree(SourceTree::Files files) {
  files.try_emplace(std::string(kOutside), "# known\n");
  return SourceTree(files);
}

SourceTree With(std::string_view path, std::string_view text) {
  return Tree({{std::string(path), std::string(text)}});
}

std::vector<std::string> Texts(std::vector<TreeRefusal> found) {
  std::vector<Refusal> refusals;
  refusals.reserve(found.size());
  for (TreeRefusal &refusal : found) {
    refusals.push_back(std::move(refusal.refusal));
  }
  return TextsOfRealRules(refusals);
}

TEST(CommentNames, RefusesANameThatNoCodeHas) {
  EXPECT_THAT(
      Texts(
          CommentNames(With("dcfs/a.cc", "int x;\n// Asks the GoneThing.\n"))),
      ElementsAre(AllOf(
          StartsWith("dcfs/a.cc:2: names GoneThing, which exists nowhere"),
          HasSubstr("name what does this now, or drop the name"),
          HasSubstr("a name from another project goes in "
                    "tools/comment_names_outside.txt with its source"))));
  EXPECT_THAT(Texts(CommentNames(
                  With("dcfs/a.h", "/* One\n * calls GoneHelper. */\n"))),
              ElementsAre(StartsWith("dcfs/a.h:2: names GoneHelper")));
}

TEST(CommentNames, RefusesEachNameInEachPlace) {
  EXPECT_THAT(Texts(CommentNames(
                  With("dcfs/a.c", "// FooBar and BazQux, then FooBar.\n"))),
              SizeIs(3));
  EXPECT_THAT(
      Texts(CommentNames(With(
          "dcfs/a.cc", "struct Alpha {};\n// AlphaBeta::GammaDelta().\n"))),
      ElementsAre(HasSubstr("AlphaBeta"), HasSubstr("GammaDelta")));
  EXPECT_THAT(Texts(CommentNames(With("dcfs/a.cc", "// Ext4Fs and V2Name.\n"))),
              SizeIs(2));
}

TEST(CommentNames, KnowsTheNamesOfCodeAndOfFiles) {
  SourceTree::Files files = {
      {"dcfs/b.h", "/* c */ void GoneHelper();\n"},
      {"dcfs/b.cc", R"(const char *k = "GoneHelper";)"},
      {"tools/x.py", "def GoneHelper(): pass\n"},
      {"tools/x.sh", "GoneHelper=1\n"},
      {"tools/x.bzl", "GoneHelper = 1\n"},
      {"tools/BUILD.bazel", R"(cc_library(name = "GoneHelper"))"},
      {"tools/x.proto", "message GoneHelper {}\n"},
      {"formal/x.tla", "GoneHelper == TRUE\n"},
      {"dcfs/GoneHelper.md", "x\n"},
      {"dcfs/GoneHelper", "x\n"},
  };
  for (const auto &[path, text] : files) {
    EXPECT_THAT(Texts(CommentNames(Tree(
                    {{"dcfs/a.cc", "// Calls GoneHelper.\n"}, {path, text}}))),
                IsEmpty())
        << path;
  }
}

TEST(CommentNames, DoesNotKnowANameOfCommentsAndProse) {
  EXPECT_THAT(Texts(CommentNames(Tree({
                  {"dcfs/a.cc", "// Calls GoneHelper.\n"},
                  {"docs/notes.md", "GoneHelper\n"},
                  {"tools/data.tsv", "GoneHelper\n"},
                  {"tools/x.py", "# GoneHelper\n"},
                  {"tools/x.sh", "# GoneHelper\n"},
                  {"formal/x.tla", "\\* GoneHelper\n(* GoneHelper *)\n"},
              }))),
              SizeIs(1));
}

struct AcceptedComment {
  std::string_view name;
  std::string_view path;
  std::string_view text;
};

class CommentNamesAccepted : public testing::TestWithParam<AcceptedComment> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(CommentNamesAccepted, HasNoRefusal) {
  EXPECT_THAT(Texts(CommentNames(With(GetParam().path, GetParam().text))),
              IsEmpty());
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Cases, CommentNamesAccepted,
    testing::Values(
        AcceptedComment{
            "KnowsTheStatusCodesOfAbseil", "dcfs/a.cc",
            "// InvalidArgument NotFound AlreadyExists PermissionDenied "
            "ResourceExhausted FailedPrecondition OutOfRange DataLoss "
            "DeadlineExceeded\n"},
        AcceptedComment{"PassesOverWhatIsNoName", "dcfs/a.cc",
                        "// Foo, bar, FOO, FOOBar, foo_bar(), fooBar, Read(), "
                        "x86Foo and Foo2; my_FooBar x_FooBar FooBar_x\n"},
        AcceptedComment{"PassesOverTheNameOfALicence", "a.cc",
                        "// SPDX-License-Identifier: PolyForm-Shield-1.0.0\n"}),
    bedrock::CaseName());

TEST(CommentNames, ReadsTheCommentsOfOurCxxAlone) {
  EXPECT_THAT(Texts(CommentNames(Tree({
                  {"tools/a.py", "# GoneThing\n"},
                  {"third_party/p/a.cc", "// GoneThing\n"},
                  {"dcfs/not_there.cc", std::nullopt},
              }))),
              IsEmpty());
}

TEST(CommentNames, KnowsTheNamesOfOtherProjectsThatAreListed) {
  auto check = [](std::string_view comment, std::string_view row) {
    return Texts(CommentNames(
        Tree({{"dcfs/a.cc", std::string(comment)},
              {std::string(kOutside), absl::StrCat("# known\n\n", row)}})));
  };
  constexpr std::string_view kRow = "SemaInit\tclang, lib/Sema/SemaInit.cpp\n";
  EXPECT_THAT(check("// Clang's SemaInit.\n", kRow), IsEmpty());
  EXPECT_THAT(
      check("// Nothing.\n", kRow),
      ElementsAre(AllOf(StartsWith("tools/comment_names_outside.txt:3: lists "
                                   "SemaInit, which no comment names"),
                        HasSubstr("delete the row"))));
  for (std::string_view row : {"SemaInit\n", "SemaInit\t \n"}) {
    EXPECT_THAT(check("// SemaInit.\n", row),
                ElementsAre(StartsWith(
                    "tools/comment_names_outside.txt:3: row has no source")));
  }
}

TEST(CommentNames, TakesAMissingListForAnEmptyOne) {
  EXPECT_THAT(
      Texts(CommentNames(SourceTree({{"dcfs/a.cc", "// SemaInit.\n"}}))),
      SizeIs(1));
}

}  // namespace
}  // namespace groundrules
