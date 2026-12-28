// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The commit-message check through its command
// (commits/commit_subjects_main.cc): canned subjects and messages, one accepted
// and one rejected for each rule.
//
// The tests use no git of the machine. This program is git too, by a link of
// that name, and answers `git interpret-trailers` with what git 2.43.0 printed
// for the message: Block() is a final trailer block, which git prints, and
// NoBlock() a body in which git finds none.

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_join.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/case_name.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "tools/script_test.h"

namespace groundrules {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::dcfs::RunScript;
using ::dcfs::ScriptNewDirectory;
using ::dcfs::ScriptOutcome;
using ::dcfs::ScriptReadFile;
using ::dcfs::ScriptWriteFile;
using ::testing::HasSubstr;
using ::testing::Not;

constexpr char kTool[] = "commits/commit_subjects";

// A string of N ASCII letters: N columns.
std::string Filler(size_t n) {
  std::string filler(n, 'x');
  return filler;
}

// The longest subject or body line (docs/rules/style/commit-subject.md), and
// the lines the check lets run longer: one with a URL and an indented code
// block.
constexpr size_t kMaxColumns = 72;
constexpr size_t kUrlColumns = 80;
constexpr size_t kCodeColumns = 90;
constexpr std::string_view kPrefix = "26.13: ";
// With "Reported-By: " before it, a trailer value over the width.
constexpr size_t kReportedByColumns = 61;

constexpr std::string_view kNoCoAuthor = "Co-Authored-By: N/A";
constexpr std::string_view kClaude =
    "Co-Authored-By: Claude Haiku 5.5 <noreply@anthropic.com>";
constexpr std::string_view kSession =
    "Claude-Session: https://claude.ai/code/session_x";

// The files the fake git answers from, in the directory it is linked in.
constexpr std::string_view kMessageFile = "message";
constexpr std::string_view kTrailersFile = "trailers";
constexpr std::string_view kLogFile = "log";
// The arguments of the last `git log`, and the directory it ran in.
constexpr std::string_view kLogCallFile = "log-call";

// A commit's body, and what git prints for the trailers of its message.
struct Body {
  std::string text;
  std::string trailers;
};

// `prose`, then the final trailer block `block`.
Body Block(std::string_view prose, std::string_view block) {
  return {.text = absl::StrCat(prose, "\n\n", block),
          .trailers = absl::StrCat(block, "\n")};
}

Body NoBlock(std::string_view text) {
  return {.text = std::string(text), .trailers = ""};
}

// What this program does as git. `directory` has the files above; without the
// one that it needs, it fails.
absl::Status FakeGit(const std::string &directory,
                     const std::vector<std::string> &args) {
  auto file = [&](std::string_view name) {
    return absl::StrCat(directory, "/", name);
  };
  if (args[1] == "log") {
    ASSIGN_OR_RETURN(std::string cwd, bedrock::syscalls::getcwd());
    RETURN_IF_ERROR(
        ScriptWriteFile(file(kLogCallFile),
                        absl::StrCat(absl::StrJoin(args, " "), " in ", cwd)));
    ASSIGN_OR_RETURN(std::string log, ScriptReadFile(file(kLogFile)));
    absl::PrintF("%s", log);
    return absl::OkStatus();
  }
  // Without --no-divider, a `---` line would end the message.
  std::string path = args.back();
  if (args != std::vector<std::string>{"git", "interpret-trailers", "--parse",
                                       "--no-divider", path}) {
    return bedrock::InvalidArgumentErrorBuilder() << absl::StrJoin(args, " ");
  }
  ASSIGN_OR_RETURN(std::string message, ScriptReadFile(path));
  ASSIGN_OR_RETURN(std::string expected, ScriptReadFile(file(kMessageFile)));
  if (message != expected) {
    return bedrock::InvalidArgumentErrorBuilder() << message;
  }
  ASSIGN_OR_RETURN(std::string trailers, ScriptReadFile(file(kTrailersFile)));
  absl::PrintF("%s", trailers);
  return absl::OkStatus();
}

class CommitSubjectsTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ASSERT_OK_AND_ASSIGN(std::string cwd, bedrock::syscalls::getcwd());
    tool_ = absl::StrCat(cwd, "/", kTool);
    ASSERT_OK_AND_ASSIGN(work_, ScriptNewDirectory("work"));
    ASSERT_OK_AND_ASSIGN(git_, ScriptNewDirectory("work/git-bin"));
    ASSERT_OK_AND_ASSIGN(std::string self,
                         bedrock::syscalls::readlink("/proc/self/exe"));
    ASSERT_THAT(bedrock::syscalls::symlink(self, absl::StrCat(git_, "/git")),
                IsOk());
  }

  // The command with `args`, its output and errors together, in an environment
  // that has nothing but the fake git and `environment`.
  ScriptOutcome Run(
      const std::vector<std::string> &args, std::string_view input = "",
      std::vector<std::pair<std::string, std::string>> environment = {}) {
    std::string path = absl::StrCat(work_, "/input");
    EXPECT_THAT(ScriptWriteFile(path, input), IsOk());
    environment.emplace_back("PATH", git_);
    absl::StatusOr<ScriptOutcome> run =
        RunScript(tool_, args,
                  {.stdin_file = path,
                   .environment = environment,
                   .replace_environment = true});
    if (!run.ok()) return {.exit_code = -1, .output = run.status().ToString()};
    return *std::move(run);
  }

  ScriptOutcome RunOver(std::string_view mode, std::string_view input) {
    return Run({std::string(mode)}, input);
  }

  void Accepts(std::string_view subject) {
    ScriptOutcome run = RunOver("--stdin", absl::StrCat(subject, "\n"));
    EXPECT_EQ(run.exit_code, 0)
        << "rejected a good subject: " << subject << "\n"
        << run.output;
  }

  void Rejects(std::string_view subject) {
    ScriptOutcome run = RunOver("--stdin", absl::StrCat(subject, "\n"));
    EXPECT_EQ(run.exit_code, 1) << "accepted a bad subject: " << subject;
    EXPECT_THAT(run.output, HasSubstr(subject))
        << "the failure does not name the subject";
  }

  // `HASH<TAB>SUBJECT`, a newline and the body, NUL-terminated (as
  // `git log -z --format='%h%x09%B'`).
  static std::string Message(std::string_view subject, std::string_view body) {
    return absl::StrCat("abc1234\t", subject, "\n", body, "\n",
                        std::string(1, '\0'));
  }

  // Makes the fake git answer for the message of `subject` and `body`.
  void SetGitAnswer(std::string_view subject, const Body &body) {
    EXPECT_THAT(ScriptWriteFile(absl::StrCat(git_, "/", kMessageFile),
                                absl::StrCat(subject, "\n", body.text, "\n\n")),
                IsOk());
    EXPECT_THAT(
        ScriptWriteFile(absl::StrCat(git_, "/", kTrailersFile), body.trailers),
        IsOk());
  }

  void AcceptsMessage(std::string_view subject, const Body &body) {
    SetGitAnswer(subject, body);
    ScriptOutcome run =
        RunOver("--stdin-messages", Message(subject, body.text));
    EXPECT_EQ(run.exit_code, 0)
        << "rejected a good message: " << subject << "\n"
        << run.output;
  }

  void RejectsMessage(std::string_view subject, const Body &body,
                      std::string_view reason) {
    SetGitAnswer(subject, body);
    ScriptOutcome run =
        RunOver("--stdin-messages", Message(subject, body.text));
    EXPECT_EQ(run.exit_code, 1) << "accepted a bad message: " << subject;
    EXPECT_THAT(run.output, HasSubstr(reason))
        << "wrong failure for " << subject;
  }

  std::string tool_;
  std::string work_;
  // The directory of the fake git and of its files.
  std::string git_;
};

// No argument, or three of which the first is not `--workspace=DIR`, is a
// usage error (2), not a range.
TEST_F(CommitSubjectsTest, AWrongNumberOfArgumentsIsAUsageError) {
  for (const std::vector<std::string> &args :
       {std::vector<std::string>{}, std::vector<std::string>{"a", "b"},
        std::vector<std::string>{"--workspace=x", "a", "b"}}) {
    ScriptOutcome run = Run(args);
    EXPECT_EQ(run.exit_code, 2) << absl::StrJoin(args, " ");
    EXPECT_THAT(run.output, HasSubstr("usage: commit_subjects"));
  }
}

TEST_F(CommitSubjectsTest, ASubjectIsAtMost72Columns) {
  Accepts(Filler(kMaxColumns));
  Accepts("Fix the thing");
  Rejects(Filler(kMaxColumns + 1));
}

class CommitSubjectsOfStdinTest : public CommitSubjectsTest,
                                  public testing::WithParamInterface<
                                      bedrock::NamedInput<std::string_view>> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(CommitSubjectsOfStdinTest, Pass) {
  EXPECT_EQ(RunOver("--stdin", GetParam().input).exit_code, 0);
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Cases, CommitSubjectsOfStdinTest,
    testing::Values(
        // An empty range (no commits) passes.
        bedrock::NamedInput<std::string_view>{"NoSubjectsPass", ""},
        // Subject-only input (--stdin, --stdin-log) carries no body, so the
        // trailer is judged only on messages.
        bedrock::NamedInput<std::string_view>{
            "SubjectOnlyInputIsNotJudgedOnTrailers", "26.13: short\n"}),
    bedrock::CaseName());

// A list with one bad subject among good ones fails and names only it.
TEST_F(CommitSubjectsTest, AMixedListNamesOnlyTheBadSubject) {
  ScriptOutcome run = RunOver(
      "--stdin",
      absl::StrCat("26.8: fine\n", Filler(kMaxColumns + 1), "\nplan: fine\n"));
  EXPECT_NE(run.exit_code, 0) << "a mixed list passed";
  EXPECT_THAT(run.output,
              HasSubstr(absl::StrCat(" ", Filler(kMaxColumns + 1))));
  EXPECT_THAT(run.output, Not(HasSubstr("26.8")));
}

// --stdin-log carries a hash per subject, and the failure names the hash of
// the offending commit and only that one.
TEST_F(CommitSubjectsTest, ALogNamesTheHashOfTheBadCommitOnly) {
  ScriptOutcome run =
      RunOver("--stdin-log",
              absl::StrCat("abc1234\t26.8: fine\ndef5678\t",
                           Filler(kMaxColumns + 1), "\n0a1b2c3\tplan: fine\n"));
  EXPECT_NE(run.exit_code, 0) << "a bad subject in a log passed";
  EXPECT_THAT(run.output, HasSubstr("def5678"));
  EXPECT_THAT(run.output, HasSubstr(Filler(kMaxColumns + 1)));
  EXPECT_THAT(run.output, Not(HasSubstr("abc1234")));
  EXPECT_THAT(run.output, Not(HasSubstr("0a1b2c3")));
  EXPECT_EQ(RunOver("--stdin-log", "abc1234\t26.8: fine\n").exit_code, 0);
}

// A 72-column subject passes, a 73-column one fails and is named.
TEST_F(CommitSubjectsTest, AMessagesSubjectIsAtMost72Columns) {
  Body trailer = Block("Plain body.", kNoCoAuthor);
  AcceptsMessage(absl::StrCat(kPrefix, Filler(kMaxColumns - kPrefix.size())),
                 trailer);
  RejectsMessage(
      absl::StrCat(kPrefix, Filler(kMaxColumns - kPrefix.size() + 1)), trailer,
      absl::StrCat("subject is 73 columns (max 72): abc1234 26.13: ",
                   Filler(kMaxColumns - kPrefix.size() + 1),
                   "; fix: shorten the subject to at most 72 columns; see "
                   "docs/rules/style/commit-subject.md\n"));
}

// A 73-column body line fails and is named by its number; the same width is
// fine at 72.
TEST_F(CommitSubjectsTest, ABodyLineIsAtMost72Columns) {
  AcceptsMessage(
      "26.13: short",
      Block(absl::StrCat("Para one.\n", Filler(kMaxColumns)), kNoCoAuthor));
  RejectsMessage(
      "26.13: short",
      Block(absl::StrCat("Para one.\n", Filler(kMaxColumns + 1)), kNoCoAuthor),
      absl::StrCat("body line 2 is 73 columns (max 72): abc1234 ",
                   Filler(kMaxColumns + 1),
                   "; fix: wrap the line at 72 columns, or indent it if it "
                   "quotes a capture byte for byte; see "
                   "docs/rules/style/commit-body.md\n"));
}

// Exempt body lines: a URL, a quote, an indented block, a tab block.
TEST_F(CommitSubjectsTest, SomeLongBodyLinesAreExempt) {
  AcceptsMessage(
      "26.13: short",
      Block(absl::StrCat("See https://example.com/", Filler(kUrlColumns),
                         " for it.\n> quoted ", Filler(kUrlColumns),
                         "\nExample:\n\n    ", Filler(kCodeColumns), "\n\t",
                         Filler(kCodeColumns)),
            kNoCoAuthor));
}

// A known trailer key that starts a line outside the final trailer block is
// refused, naming the key: the gate reads these keys from the last paragraph
// only (git interpret-trailers --parse), so one elsewhere would be ignored.
TEST_F(CommitSubjectsTest, AKnownKeyOutsideTheFinalTrailerBlockIsRefused) {
  for (std::string_view key : {"Weakens", "Russ-approved"}) {
    RejectsMessage(
        "26.13: short",
        Block(absl::StrCat("Did the work.\n\n", key, ": a value\n\nMore text."),
              kNoCoAuthor),
        absl::StrCat("trailer ", key,
                     ": starts a line outside the final trailer block: "
                     "abc1234 26.13: short; fix: move the `",
                     key,
                     ":` line into the last paragraph; see "
                     "docs/rules/style/commit-body.md\n"));
    AcceptsMessage("26.13: short",
                   Block("Did the work.\n\nMore text.",
                         absl::StrCat(key, ": a value\n", kNoCoAuthor)));
  }
}

// git accepts a space before the colon, `Key : value`: a stray one is
// refused, and a stray `Key: v` is not hidden by one in the final block.
TEST_F(CommitSubjectsTest, ASpaceBeforeTheColonDoesNotHideAKey) {
  RejectsMessage(
      "26.13: short", Block("Did the work.\n\nWeakens : a value", kNoCoAuthor),
      "trailer Weakens: starts a line outside the final trailer block");
  RejectsMessage(
      "26.13: short",
      Body{.text = absl::StrCat("Did the work.\n\nRuss-approved: a\n\nMore "
                                "text.\n\nRuss-approved : b\n",
                                kNoCoAuthor),
           .trailers = absl::StrCat("Russ-approved: b\n", kNoCoAuthor, "\n")},
      "trailer Russ-approved: starts a line outside the final "
      "trailer block");
  AcceptsMessage(
      "26.13: short",
      Body{.text = absl::StrCat("Did the work.\n\nMore text.\n\nWeakens : a "
                                "value\n",
                                kNoCoAuthor),
           .trailers = absl::StrCat("Weakens: a value\n", kNoCoAuthor, "\n")});
}

struct RejectedMessage {
  std::string_view name;
  std::string_view subject;
  std::string_view prose;
  std::string_view trailers;
  std::string_view message;
};

class RejectedMessageTest
    : public CommitSubjectsTest,
      public testing::WithParamInterface<RejectedMessage> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(RejectedMessageTest, IsRefused) {
  RejectsMessage(GetParam().subject,
                 Block(GetParam().prose, GetParam().trailers),
                 GetParam().message);
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Cases, RejectedMessageTest,
    testing::Values(
        // Case does not matter to git, so it does not to the check.
        RejectedMessage{"CaseOfAKeyDoesNotMatter", "26.13: short",
                        "Did the work.\n\nweakens: a value", kNoCoAuthor,
                        "starts a line outside the final trailer block"},
        // A trailer under a bad spelling is refused on an agent commit too.
        RejectedMessage{
            "ABadCoAuthorIsRefusedOnAnAgentCommitToo", "agents: short",
            "Did the work.", "Co-Authored-By: Claude Haiku 5.5",
            "malformed Co-Authored-By value: abc1234 agents: short"}),
    bedrock::CaseName());

// Co-Authored-By is one of the keys.
TEST_F(CommitSubjectsTest, CoAuthoredByIsOneOfTheKeys) {
  RejectsMessage("26.13: short",
                 Block(absl::StrCat("Did the work.\n\n", kClaude),
                       absl::StrCat("Reviewed-By: someone\n", kNoCoAuthor)),
                 "trailer Co-Authored-By: starts a line outside the final "
                 "trailer block");
}

struct AcceptedMessage {
  std::string_view name;
  std::string_view subject;
  std::string_view prose;
  std::string_view trailers;
};

class AcceptedMessageTest
    : public CommitSubjectsTest,
      public testing::WithParamInterface<AcceptedMessage> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(AcceptedMessageTest, Passes) {
  AcceptsMessage(GetParam().subject,
                 Block(GetParam().prose, GetParam().trailers));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Cases, AcceptedMessageTest,
    testing::Values(
        // A key inside a line, or an indented one, is prose.
        AcceptedMessage{"AKeyInsideALineOrIndentedIsProse", "26.13: short",
                        "Names the Weakens: trailer mid-line, and\n"
                        "  Russ-approved: a indented.",
                        kNoCoAuthor},
        // A `---` line in a body does not end the message (--no-divider,
        // git-interpret-trailers(1)), so the trailers after it still count.
        AcceptedMessage{"ADividerLineDoesNotEndTheMessage", "agents: short",
                        "Did the work.\n\n---", kClaude}),
    bedrock::CaseName());

// A missing Co-Authored-By trailer fails on an agent commit (a Claude-Session
// line or an agents: subject) and is fine once the trailer is there.
TEST_F(CommitSubjectsTest, AMissingCoAuthorTrailerFailsOnAnAgentCommit) {
  RejectsMessage(
      "26.13: short", Block("Did the work.", kSession),
      "missing Co-Authored-By trailer in the final trailer block: abc1234 "
      "26.13: short; fix: name the model that wrote the commit, as "
      "`Co-Authored-By: Name <address>`; `Co-Authored-By: N/A` only "
      "if none did; see docs/rules/style/commit-body.md\n");
  AcceptsMessage("26.13: short",
                 Block("Did the work.", absl::StrCat(kClaude, "\n", kSession)));
}

// Other trailers may share the final block, before or after Co-Authored-By.
TEST_F(CommitSubjectsTest, OtherTrailersMayShareTheFinalBlock) {
  AcceptsMessage(
      "26.13: short",
      Block("Did the work.",
            absl::StrCat(
                "Reported-By: Hamming\n", kClaude,
                "\nReviewed-By: claude-opus-5-5 (dcfs-reviewer, MERGE)\n",
                kSession)));
}

// The Co-Authored-By trailer is in the final trailer block: one in an earlier
// paragraph does not count.
TEST_F(CommitSubjectsTest, ACoAuthorInAnEarlierParagraphDoesNotCount) {
  RejectsMessage("26.13: short",
                 Block(absl::StrCat("Did the work.\n\n", kClaude,
                                    "\n\nMore text after it."),
                       kSession),
                 "missing Co-Authored-By trailer in the final trailer block: "
                 "abc1234 26.13: short");
}

// git reads a paragraph that mixes prose and trailers as a trailer block only
// if one of the trailers is git-generated or configured
// (git-interpret-trailers(1)); neither of these is, so neither counts.
TEST_F(CommitSubjectsTest, AParagraphOfProseAndTrailersIsNotATrailerBlock) {
  RejectsMessage("26.13: short",
                 NoBlock(absl::StrCat("Did the work.\n\nSee the log.\n",
                                      kClaude, "\n", kSession)),
                 "missing Co-Authored-By trailer in the final trailer block: "
                 "abc1234 26.13: short");
}

// Being a trailer exempts only Co-Authored-By and Claude-Session from 72
// columns.
TEST_F(CommitSubjectsTest, OnlyTwoTrailersAreExemptFromTheWidth) {
  RejectsMessage("26.13: short",
                 Block("Did the work.",
                       absl::StrCat("Reported-By: ", Filler(kReportedByColumns),
                                    "\n", kClaude)),
                 "body line 3 is 74 columns (max 72)");
  RejectsMessage("agents: short", NoBlock("Did the work."),
                 "missing Co-Authored-By trailer in the final trailer block: "
                 "abc1234 agents: short");
  AcceptsMessage("agents: F985: an agent instruction edit",
                 Block("Did the work.", kClaude));
}

// Every commit names its co-author: a human commit with no trailer is
// refused, and N/A is the value for no co-author.
TEST_F(CommitSubjectsTest, EveryCommitNamesItsCoAuthor) {
  RejectsMessage("26.13: short", NoBlock("Did the work."),
                 "missing Co-Authored-By trailer in the final trailer block: "
                 "abc1234 26.13: short");
  AcceptsMessage("26.13: short", Block("Did the work.", kNoCoAuthor));
  AcceptsMessage("26.13: short", Block("Did the work.",
                                       "Co-Authored-By: Jane Doe "
                                       "<jane@example.invalid>"));
}

// A value that is neither N/A nor Name <address> is refused and named.
TEST_F(CommitSubjectsTest, AMalformedCoAuthorValueIsRefused) {
  constexpr std::string_view kReason =
      "malformed Co-Authored-By value: abc1234 26.13: short";
  RejectsMessage(
      "26.13: short", Block("Did the work.", "Co-Authored-By: Jane Doe"),
      "malformed Co-Authored-By value: abc1234 26.13: short (want N/A or "
      "Name <address>): Jane Doe; fix: write "
      "`Co-Authored-By: Name <address>`, or `Co-Authored-By: N/A` if no "
      "model wrote the commit; see docs/rules/style/commit-body.md\n");
  RejectsMessage("26.13: short",
                 Block("Did the work.", "Co-Authored-By: N/A (human)"),
                 kReason);
  RejectsMessage(
      "26.13: short",
      Block("Did the work.", "Co-Authored-By: <jane@example.invalid>"),
      kReason);
  RejectsMessage("26.13: short",
                 Block("Did the work.",
                       "Co-Authored-By: Jane Doe "
                       "<jane@example.invalid>\nCo-Authored-By: Jane Doe <"),
                 kReason);
}

// Git matches the key without regard to case, so the check does too, and
// judges every line that matches.
TEST_F(CommitSubjectsTest, TheKeyOfACoAuthorMatchesInAnyCase) {
  AcceptsMessage("26.13: short", Block("Did the work.", "Co-authored-by: N/A"));
  RejectsMessage("26.13: short",
                 Block("Did the work.",
                       absl::StrCat(kNoCoAuthor, "\nco-authored-by: junk")),
                 "malformed Co-Authored-By value: abc1234 26.13: short");
}

// A Co-Authored-By line right under the subject is in the title paragraph, no
// trailer block to git (git-interpret-trailers(1)).
TEST_F(CommitSubjectsTest, ALineRightUnderTheSubjectIsNoTrailerBlock) {
  RejectsMessage("agents: short", NoBlock(kClaude),
                 "missing Co-Authored-By trailer in the final trailer block: "
                 "abc1234 agents: short");
}

// A git that fails is reported as such, not as a missing trailer.
TEST_F(CommitSubjectsTest, AFailingGitIsReportedAsSuch) {
  // The fake git fails: it has no answer.
  ScriptOutcome run =
      RunOver("--stdin-messages",
              Message("agents: short", Block("Did the work.", kClaude).text));
  EXPECT_EQ(run.exit_code, 1);
  EXPECT_THAT(run.output,
              HasSubstr("git interpret-trailers failed: abc1234 agents: short; "
                        "fix: check that `git interpret-trailers --parse` runs "
                        "here and that /tmp is writable, then check the commit "
                        "again; see docs/rules/style/commit-body.md\n"));
}

// A range is read with git, without its merge commits, in the checkout that
// `bazel run` names.
TEST_F(CommitSubjectsTest, ARangeIsReadWithGit) {
  Body body = Block("Did the work.", kClaude);
  SetGitAnswer("26.13: short", body);
  ASSERT_THAT(ScriptWriteFile(absl::StrCat(git_, "/", kLogFile),
                              Message("26.13: short", body.text)),
              IsOk());
  ScriptOutcome run = Run({"a..b"}, "", {{"BUILD_WORKSPACE_DIRECTORY", work_}});
  EXPECT_EQ(run.exit_code, 0) << run.output;
  EXPECT_THAT(ScriptReadFile(absl::StrCat(git_, "/", kLogCallFile)),
              IsOkAndHolds(absl::StrCat(
                  "git log --no-merges -z --format=%h%x09%B a..b in ", work_)));

  ASSERT_THAT(ScriptWriteFile(absl::StrCat(git_, "/", kLogFile),
                              Message(Filler(kMaxColumns + 1), body.text)),
              IsOk());
  run = Run({"a..b"});
  EXPECT_EQ(run.exit_code, 1);
  EXPECT_THAT(run.output, HasSubstr("subject is 73 columns"));
}

// A range with no base, or the id of no commit for one, is its tip alone.
// --workspace is stronger than the environment.
TEST_F(CommitSubjectsTest, ARangeWithNoBaseIsItsTip) {
  ASSERT_THAT(ScriptWriteFile(absl::StrCat(git_, "/", kLogFile), ""), IsOk());
  for (const std::string &base : {std::string(), std::string(40, '0')}) {
    ScriptOutcome run =
        Run({absl::StrCat("--workspace=", git_), absl::StrCat(base, "..b")}, "",
            {{"BUILD_WORKSPACE_DIRECTORY", work_}});
    EXPECT_EQ(run.exit_code, 0) << run.output;
    EXPECT_THAT(
        ScriptReadFile(absl::StrCat(git_, "/", kLogCallFile)),
        IsOkAndHolds(absl::StrCat(
            "git log --no-merges -z --format=%h%x09%B -n 1 b in ", git_)));
  }
}

// A range that git cannot read is no verdict (2), not an accepted range.
TEST_F(CommitSubjectsTest, ARangeThatGitCannotReadIsNoVerdict) {
  ScriptOutcome run = RunOver("a..b", "");
  EXPECT_EQ(run.exit_code, 2) << run.output;
  EXPECT_THAT(run.output, HasSubstr("git log a..b failed"));
}

// So are a PATH with no git, and a checkout that is not there.
TEST_F(CommitSubjectsTest, ARangeWithNoGitOnPathIsNoVerdict) {
  ASSERT_THAT(bedrock::syscalls::unlink(absl::StrCat(git_, "/git")), IsOk());
  ScriptOutcome run = RunOver("HEAD~1..HEAD", "");
  EXPECT_EQ(run.exit_code, 2) << run.output;
  EXPECT_THAT(run.output, HasSubstr("commit_subjects: "));
  EXPECT_THAT(run.output, HasSubstr("git"));
}

TEST_F(CommitSubjectsTest, AMissingWorkspaceIsNoVerdict) {
  ScriptOutcome run =
      Run({absl::StrCat("--workspace=", work_, "/missing"), "a..b"});
  EXPECT_EQ(run.exit_code, 2) << run.output;
  EXPECT_THAT(run.output, HasSubstr("commit_subjects: "));
}

}  // namespace
}  // namespace groundrules

// The standard library throws only on allocation failure, which this test does
// not handle (no catch).
// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc escapes.
int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  // The one place argv gets a length (bedrock/span_of.h).
  std::span<char *> argv_span =
      bedrock::SpanOf(argv, static_cast<size_t>(argc));
  std::vector<std::string> args(argv_span.begin(), argv_span.end());
  if (args.front() == "git") {
    // The command's PATH is the fake git's directory alone.
    absl::Status result = groundrules::FakeGit(::dcfs::ScriptEnv("PATH"), args);
    if (result.ok()) return 0;
    absl::FPrintF(stderr, "%s\n", result.ToString());
    return 1;
  }
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
