// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, and none tried: what is read is found by regular expressions in a
// text of any length, and crux-llvm has no stand-in for RE2.
#include "weakens/new_tests.h"

#include <array>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/container/flat_hash_map.h"
#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "bedrock/status.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "groundrules/refusal.h"
#include "groundrules/refusal_testonly.h"
#include "gtest/gtest.h"
#include "weakens/command_runner.h"

namespace groundrules {
namespace {

using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;
using ::testing::AllOf;
using ::testing::ElementsAre;
using ::testing::EndsWith;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::SizeIs;
using ::testing::StartsWith;

constexpr std::string_view kNew = "TEST(S, New) { f(); }\n";

TEST(NewTestsWithoutReason, RefuseANewCaseAndNameTheRule) {
  EXPECT_THAT(
      TextsOfRealRules(NewTestsWithoutReason(
          {{.path = "a_test.cc",
            .before = "TEST(S, Old) { g(); }\n",
            .after = "TEST(S, Old) { g(); }\nTEST(S, New) { f(); }\n"}})),
      ElementsAre(AllOf(
          StartsWith("a_test.cc:2: the new test S.New does not say why it is "
                     "no proof; fix: prove it (PROVED_TEST); "),
          EndsWith("; see docs/rules/style/proofs-instead-of-tests.md"))));
}

TEST(NewTestsWithoutReason, TakeAReasonOfTheCaseOrOfTheFile) {
  constexpr auto kReasons = std::to_array<std::string_view>({
      "// No proof: tried crux-llvm, which cannot run RE2.\n",
      "// Reads it.\n// Tests and no\n// proof: none was tried.\n",
      "/* No proof, and\n * none tried: it asks the kernel. */\n",
      "// No proof: tried it, too slow.\n\n#include \"a.h\"\n\nint x;\n",
  });
  for (std::string_view reason : kReasons) {
    EXPECT_THAT(NewTestsWithoutReason(
                    {{.path = "a.cc", .after = absl::StrCat(reason, kNew)}}),
                IsEmpty())
        << reason;
  }
}

TEST(NewTestsWithoutReason, RefuseWhatIsNoReasonOfTheCase) {
  constexpr auto kNoReasons = std::to_array<std::string_view>({
      "// Reads it.\n",
      // Not what was tried.
      "// No proof: the kernel answers.\n",
      // Not that it is no proof.
      "// Tried with every flag, which is proof enough.\n",
      // Another case's.
      "// No proof: tried it.\nTEST_F(Old, A) { f(1); }\n",
      // Not beside the case, nor above the first #include.
      "// No proof: tried it.\n\n",
      "#include \"a.h\"\n// No proof: tried it.\n\n",
      // No comment.
      "x = \"No proof: tried it.\";\n",
  });
  for (std::string_view text : kNoReasons) {
    EXPECT_THAT(NewTestsWithoutReason({{.path = "a.cc",
                                        .before = "TEST_F(Old, A) { f(1); }\n",
                                        .after = absl::StrCat(text, kNew)}}),
                SizeIs(1))
        << text;
  }
}

TEST(NewTestsWithoutReason, PassOverACaseThatIsNotNew) {
  struct Files {
    std::string_view what;
    std::vector<ChangedFile> files;
  };
  std::vector<Files> not_new = {
      {.what = "another body",
       .files = {{.path = "a.cc",
                  .before = "TEST(S, New) { g(); }",
                  .after = std::string(kNew)}}},
      {.what = "another name",
       .files = {{.path = "a.cc",
                  .before = "TEST(T, Old) {\n  f();  // why\n}",
                  .after = std::string(kNew)}}},
      {.what = "another file and body",
       .files = {{.path = "a.cc", .before = "TEST(S, New) { g(); }"},
                 {.path = "b.cc", .after = std::string(kNew)}}},
      {.what = "a proof",
       .files = {{.path = "a.cc", .after = "PROVED_TEST(S, New) { f(); }"}}},
  };
  for (const auto &[what, files] : not_new) {
    EXPECT_THAT(NewTestsWithoutReason(files), IsEmpty()) << what;
  }
}

TEST(NewTestsWithoutReason, RefuseACopyAndANewCaseWithAnEmptyBody) {
  EXPECT_THAT(
      NewTestsWithoutReason({{.path = "a.cc",
                              .before = std::string(kNew),
                              .after = std::string(kNew)},
                             {.path = "b.cc", .after = std::string(kNew)}}),
      SizeIs(1));
  EXPECT_THAT(NewTestsWithoutReason({{.path = "a.cc",
                                      .before = "TEST(S, Old) {}\n",
                                      .after = "TEST(S, New) {}\n"}}),
              SizeIs(1));
}

// A git that answers these commands and no others.
class ScriptedGit : public CommandRunner {
 public:
  explicit ScriptedGit(absl::flat_hash_map<std::string, CommandResult> answers)
      : answers_(std::move(answers)) {}

  absl::StatusOr<CommandResult> Run(
      std::span<const std::string> argv) override {
    std::string line = absl::StrJoin(argv, " ");
    auto answer = answers_.find(line);
    if (answer == answers_.end()) {
      return bedrock::InternalErrorBuilder() << "unscripted: " << line;
    }
    return answer->second;
  }

 private:
  absl::flat_hash_map<std::string, CommandResult> answers_;
};

TEST(CheckNewTests, GivesNoVerdictWhenOneCommandCannotRun) {
  using std::string_literals::operator""s;
  absl::flat_hash_map<std::string, CommandResult> all = {
      {"git merge-base main tip", {.output = "fork\n"}},
      {"git diff --name-status -z --no-renames fork tip",
       {.output = "M\0a.cc\0"s}},
      {"git show fork:a.cc", {.output = "int a;"}},
      {"git show tip:a.cc", {.output = "int b;"}}};
  ScriptedGit whole(all);
  ASSERT_THAT(CheckNewTests(whole, "", "main", "tip"), IsOkAndHolds(IsEmpty()));
  for (const auto &[command, answer] : all) {
    absl::flat_hash_map<std::string, CommandResult> others = all;
    others.erase(command);
    ScriptedGit git(std::move(others));
    EXPECT_THAT(CheckNewTests(git, "", "main", "tip"),
                StatusIs(absl::StatusCode::kInternal,
                         HasSubstr("unscripted: " + command)));
  }
}

TEST(CheckNewTests, ReadsTheChangedCxxFilesOfARange) {
  using std::string_literals::operator""s;
  std::string changed = "A\0a.cc\0D\0b.cc\0M\0c.h\0M\0d.md\0"s;
  ScriptedGit from_base(
      {{"git merge-base main tip", {.output = "fork\n"}},
       {"git diff --name-status -z --no-renames fork tip", {.output = changed}},
       {"git show tip:a.cc", {.output = "TEST(S, A) { a(); }"}},
       {"git show fork:b.cc", {.output = "TEST(S, B) { b(); }"}},
       {"git show fork:c.h", {.output = ""}},
       {"git show tip:c.h",
        {.output = "TEST(S, B) { b(); }\nTEST(S, C) { c(); }"}}});
  ASSERT_OK_AND_ASSIGN(std::vector<Refusal> refusals,
                       CheckNewTests(from_base, "", "main", "tip"));
  EXPECT_THAT(TextsOfRealRules(refusals),
              ElementsAre(StartsWith("a.cc:1: the new test S.A "),
                          StartsWith("c.h:2: the new test S.C ")));

  ScriptedGit from_first(
      {{"git rev-list --parents -n 1 one", {.output = "one zero other\n"}},
       {"git diff --name-status -z --no-renames zero tip",
        {.output = "A\0a.cc\0"s}},
       {"git show tip:a.cc", {.output = "int a;"}}});
  ASSERT_OK_AND_ASSIGN(refusals, CheckNewTests(from_first, "one", "", "tip"));
  EXPECT_THAT(refusals, IsEmpty());
}

TEST(CheckNewTests, ReadsAllOfTheFirstCommitOfAHistory) {
  using std::string_literals::operator""s;
  ScriptedGit git({{"git rev-list --parents -n 1 root", {.output = "root\n"}},
                   {"git diff --name-status -z --no-renames "
                    "4b825dc642cb6eb9a060e54bf8d69288fbee4904 root",
                    {.output = "A\0a.cc\0"s}},
                   {"git show root:a.cc", {.output = "TEST(S, A) { a(); }"}}});
  ASSERT_OK_AND_ASSIGN(std::vector<Refusal> refusals,
                       CheckNewTests(git, "root", "", "root"));
  EXPECT_THAT(refusals, SizeIs(1));
}

TEST(CheckNewTests, GivesNoVerdictWhenGitFails) {
  ScriptedGit git(
      {{"git rev-list --parents -n 1 one",
        {.exit_code = kGitFatal, .output = "fatal: bad revision"}}});
  EXPECT_THAT(CheckNewTests(git, "one", "", "tip"),
              StatusIs(absl::StatusCode::kInternal,
                       HasSubstr("exit 128: fatal: bad revision")));
}

}  // namespace
}  // namespace groundrules
