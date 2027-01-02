// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No git runs here: the answers are what git 2.43.0 printed for a repository of
// these files.
#include "tools/coverage/git_range.h"

// SIGKILL is declared here, not in <csignal>.
// NOLINTNEXTLINE(modernize-deprecated-headers): as above.
#include <signal.h>

#include <string>
#include <string_view>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/container/btree_map.h"
#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "bedrock/status.h"
#include "bedrock/subprocess.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "re2/re2.h"
#include "tools/coverage/unchanged_lines.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;
using ::testing::ElementsAre;
using ::testing::FieldsAre;
using ::testing::HasSubstr;
using ::testing::Pair;
using std::string_view_literals::operator""sv;

// A namespace goes, with its qualifier in a call; a function comes; and the
// text of a raw string changes.
constexpr std::string_view kDiff = R"(diff --git a/tools/names.h b/tools/names.h
--- a/tools/names.h
+++ b/tools/names.h
@@ -1 +1 @@
-namespace app::old {
+namespace app {
@@ -3 +3 @@ int One();
-}  // namespace app::old
+}  // namespace app
diff --git a/tools/r.cc b/tools/r.cc
--- a/tools/r.cc
+++ b/tools/r.cc
@@ -2 +2 @@ const char *kText = R"(
-http://a
+http://b
diff --git a/tools/w.cc b/tools/w.cc
--- a/tools/w.cc
+++ b/tools/w.cc
@@ -1 +1 @@
-int W() { return old::One(); }
+int W() { return One(); }
@@ -2,0 +3 @@ int x;
+int V() { return 2; }
)";
// How wait(2) gives an exit status.
constexpr int kExitedWithOne = 1 << 8;
constexpr int kExitedWithFatal = 128 << 8;
constexpr ProgramRun NoMatch() { return {.wait_status = kExitedWithOne}; }

// git over the repository of kDiff.
class FakeGit {
 public:
  absl::StatusOr<ProgramRun> operator()(
      const std::vector<std::string> &arguments) {
    calls.push_back(arguments);
    if (absl::c_linear_search(arguments, missing)) {
      return NotFoundErrorBuilder() << "no git";
    }
    if (arguments[0] == "merge-base") return fork;
    if (absl::c_linear_search(arguments, "diff")) return diff;
    const std::string &revision = arguments[arguments.size() - 2];
    if (absl::c_linear_search(arguments, "-l")) return declared;
    return revision == "HEAD" ? raw_at_head : raw_at_base;
  }

  ProgramRun fork = {.output = "f0a4\n"};
  ProgramRun diff = {.output = std::string(kDiff)};
  ProgramRun declared = NoMatch();
  ProgramRun raw_at_head = {.output =
                                std::string("HEAD:tools/r.cc\0"
                                            "1\0const char *kText = R\"(\n"
                                            "HEAD:tools/r.cc\0"
                                            "9\0R\"(\n"sv)};
  ProgramRun raw_at_base = NoMatch();
  // The command for which git is not found.
  std::string missing;
  std::vector<std::vector<std::string>> calls;
};

GitRange Range() {
  return {.base = "main", .head = "HEAD", .outer_namespace = "app"};
}

std::string Rows(FakeGit &git) {
  absl::StatusOr<absl::btree_map<std::string, AddedLines>> files =
      AddedLinesOfRange(Range(), git);
  return files.ok() ? FormatUnchangedRows(*files) : files.status().ToString();
}

// The commit where the head left main is the base, not what main is now.
TEST(AddedLinesOfRangeTest, AskGitForTheDiffAndTheRest) {
  FakeGit git;
  EXPECT_EQ(Rows(git),
            "file 2 tools/names.h\nunchanged 1 tools/names.h\n"
            "unchanged 3 tools/names.h\nfile 1 tools/r.cc\n"
            "file 2 tools/w.cc\nunchanged 1 tools/w.cc\n");
  EXPECT_THAT(
      git.calls,
      ElementsAre(
          ElementsAre("merge-base", "main", "HEAD"),
          ElementsAre("-c", "core.quotepath=off", "diff",
                      "--diff-algorithm=myers", "-U0", "--no-color",
                      "--no-ext-diff", "f0a4", "HEAD", "--"),
          ElementsAre("grep", "-l", "-E", DeclarationOf("old"), "HEAD", "--"),
          ElementsAre("grep", "-n", "-z", "-F", "-e", "R\"", "HEAD", "--"),
          ElementsAre("grep", "-n", "-z", "-F", "-e", "R\"", "f0a4", "--")));
}

TEST(AddedLinesOfRangeTest, ANamespaceThatAFileStillDeclaresIsNotRetired) {
  FakeGit git;
  git.declared = {.output = "HEAD:tools/other.h\n"};
  EXPECT_THAT(Rows(git), HasSubstr("file 2 tools/w.cc\n"));
  EXPECT_THAT(Rows(git), Not(HasSubstr("unchanged 1 tools/w.cc\n")));
}

// A comment is text in a file that holds a raw string, or held one: `http://a`
// would else be the token `http:`.
TEST(AddedLinesOfRangeTest, AFileWithARawStringIsComparedAsText) {
  FakeGit git;
  git.raw_at_base = {.output = std::string("f0a4:tools/r.cc\0"
                                           "1\0R\"(\n"sv)};
  git.raw_at_head = NoMatch();
  EXPECT_THAT(Rows(git), Not(HasSubstr("unchanged 2 tools/r.cc")));
  git.raw_at_base = NoMatch();
  EXPECT_THAT(Rows(git), HasSubstr("unchanged 2 tools/r.cc"));
  // What git says of a binary file has no number.
  git.raw_at_head = {.output =
                         std::string("Binary file HEAD:tools/x.bin matches\n"
                                     "HEAD:tools/r.cc\0none\0R\"(\n"sv)};
  EXPECT_THAT(Rows(git), HasSubstr("unchanged 2 tools/r.cc"));
}

TEST(ChangedLinesOfRangeTest, AreThoseThatChangeBehaviour) {
  FakeGit git;
  EXPECT_THAT(ChangedLinesOfRange(Range(), git),
              IsOkAndHolds(ElementsAre(
                  Pair("tools/r.cc", ElementsAre(FieldsAre(2, "http://b"))),
                  Pair("tools/w.cc",
                       ElementsAre(FieldsAre(3, "int V() { return 2; }"))))));
}

TEST(ChangedLinesOfRangeTest, AGitThatFailsIsAnError) {
  for (ProgramRun FakeGit::*answer :
       {&FakeGit::fork, &FakeGit::diff, &FakeGit::declared, &FakeGit::raw_at_head,
        &FakeGit::raw_at_base}) {
    FakeGit git;
    git.*answer = {.wait_status = kExitedWithFatal};
    EXPECT_THAT(ChangedLinesOfRange(Range(), git),
                StatusIs(absl::StatusCode::kInternal, HasSubstr("failed")));
    EXPECT_THAT(AddedLinesOfRange(Range(), git),
                StatusIs(absl::StatusCode::kInternal, HasSubstr("failed")));
  }
  // Two histories with no common commit: git prints nothing.
  FakeGit unrelated;
  unrelated.fork = NoMatch();
  EXPECT_THAT(ChangedLinesOfRange(Range(), unrelated),
              StatusIs(absl::StatusCode::kInternal,
                       HasSubstr("need a common commit")));
  // A diff that differs is no status 1: only --exit-code asks for that.
  FakeGit git;
  git.diff.wait_status = kExitedWithOne;
  EXPECT_THAT(ChangedLinesOfRange(Range(), git),
              StatusIs(absl::StatusCode::kInternal, "git diff failed"));
  git.diff.wait_status = SIGKILL;
  EXPECT_THAT(ChangedLinesOfRange(Range(), git),
              StatusIs(absl::StatusCode::kInternal, "git diff failed"));
  git = FakeGit();
  for (std::string_view command : {"merge-base", "diff", "grep"}) {
    git.missing = command;
    EXPECT_THAT(ChangedLinesOfRange(Range(), git),
                StatusIs(absl::StatusCode::kNotFound, "no git"));
  }
  git.missing.clear();
  git.diff = {.output = "+++ \"b/a\\tb.cc\"\n"};
  EXPECT_THAT(
      ChangedLinesOfRange(Range(), git),
      StatusIs(absl::StatusCode::kInvalidArgument, HasSubstr("quoted")));
}

// No proof: what git is asked is a fact of this test, not of our code. None was
// tried.
TEST(MovedFunctionsOfRangeTest, AskGitForTheWholeFiles) {
  FakeGit git;
  git.diff = {.output = R"(diff --git a/a.cc b/a.cc
--- a/a.cc
+++ b/a.cc
@@ -1,2 +1,2 @@
-int F() {}
 int x;
+int F() {}
)"};
  EXPECT_THAT(
      MovedFunctionsOfRange(Range(), git),
      IsOkAndHolds(ElementsAre(FieldsAre("F", "a.cc", 1, "a.cc", 2, 2))));
  EXPECT_THAT(git.calls,
              ElementsAre(ElementsAre("merge-base", "main", "HEAD"),
                          ElementsAre("-c", "core.quotepath=off", "diff",
                                      "--diff-algorithm=myers", "-U1000000",
                                      "--no-color", "--no-ext-diff", "f0a4",
                                      "HEAD", "--", "*.c", "*.cc", "*.h")));
  for (std::string_view command : {"merge-base", "diff"}) {
    git.missing = command;
    EXPECT_THAT(MovedFunctionsOfRange(Range(), git),
                StatusIs(absl::StatusCode::kNotFound, "no git"));
  }
}

// No proof: what git is asked is a fact of this test, not of our code. None was
// tried.
TEST(TextBeforeTest, IsNothingWhereNoFileWas) {
  ProgramRun listed = {.output = "a.txt\n"};
  ProgramRun shown = {.output = "text\n"};
  std::string missing;
  std::vector<std::vector<std::string>> calls;
  auto git = [&](const std::vector<std::string> &arguments)
      -> absl::StatusOr<ProgramRun> {
    calls.push_back(arguments);
    if (arguments[0] == missing) return NotFoundErrorBuilder() << "no git";
    if (arguments[0] == "merge-base") return ProgramRun{.output = "f0a4\n"};
    return arguments[0] == "show" ? shown : listed;
  };
  EXPECT_THAT(TextBefore(Range(), "a.txt", git), IsOkAndHolds("text\n"));
  EXPECT_THAT(calls, ElementsAre(ElementsAre("merge-base", "main", "HEAD"),
                                 ElementsAre("ls-tree", "--name-only", "f0a4",
                                             "--", "a.txt"),
                                 ElementsAre("show", "f0a4:a.txt")));
  for (std::string_view command : {"merge-base", "ls-tree", "show"}) {
    missing = command;
    EXPECT_THAT(TextBefore(Range(), "a.txt", git),
                StatusIs(absl::StatusCode::kNotFound, "no git"));
  }
  missing.clear();
  shown.wait_status = kExitedWithFatal;
  EXPECT_THAT(TextBefore(Range(), "a.txt", git),
              StatusIs(absl::StatusCode::kInternal, "git show failed"));
  listed.output = "";
  EXPECT_THAT(TextBefore(Range(), "a.txt", git), IsOkAndHolds(""));
  listed.wait_status = kExitedWithFatal;
  EXPECT_THAT(TextBefore(Range(), "a.txt", git),
              StatusIs(absl::StatusCode::kInternal, "git ls-tree failed"));
}

TEST(DeclarationOfTest, FindsEachShapeOfADeclaration) {
  std::string pattern = DeclarationOf("old");
  for (std::string_view line :
       {"namespace old {", "namespace app::old {", "namespace old::detail {",
        "inline namespace old {", "  namespace old", "namespace old{"}) {
    EXPECT_TRUE(RE2::PartialMatch(line, pattern)) << line;
  }
  for (std::string_view line :
       {"namespace older {", "namespace cold {", "using namespace old;",
        "}  // namespace old"}) {
    EXPECT_FALSE(RE2::PartialMatch(line, pattern)) << line;
  }
}

}  // namespace
}  // namespace bedrock
