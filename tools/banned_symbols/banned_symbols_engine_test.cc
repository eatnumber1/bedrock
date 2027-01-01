// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The check of banned symbols, over a program that breaks its list
// (fixture.cc).
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "bedrock/status.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/test_argument.h"
#include "bedrock/whole_file.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "tools/banned_symbols/banned_symbols.h"
#include "weakens/command_runner.h"
#include "weakens/process_runner.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::StatusIs;
using ::testing::AllOf;
using ::testing::Contains;
using ::testing::ElementsAre;
using ::testing::EndsWith;
using ::testing::Field;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::IsTrue;
using ::testing::Not;
using ::testing::SizeIs;
using ::testing::StartsWith;

constexpr std::string_view kFix =
    "; fix: remove it from our code; a use that does not break the rule (a "
    "syscalls wrapper, startup-only code, a test-only wrapper, a third-party "
    "library) takes an allow line in list.txt saying why, with a `Grows:` "
    "trailer (docs/rules/process/test-weakening.md); a crash symbol in our own "
    "code needs russ's approval";
constexpr std::string_view kDenyList =
    "ban realpath | no paths after startup\n"
    "ban nftw64 | no paths after startup\n"
    "ban sleep | no timers\n"
    "ban usleep | no timers\n"
    "ban alarm | no timers\n"
    "allow nothing/* realpath | the first line, which covers nothing\n";

absl::StatusOr<DenyList> Parsed(std::string_view text) {
  return ParseDenyList("list.txt", text);
}

std::vector<std::string> SplitList(std::string_view text, char separator) {
  return absl::StrSplit(text, separator, absl::SkipWhitespace());
}

// The members of `problems` about `symbol`.
std::vector<std::string> About(const std::vector<std::string> &problems,
                               std::string_view symbol) {
  std::string start = absl::StrCat("banned symbol ", symbol, " ");
  std::vector<std::string> about;
  for (const std::string &problem : problems) {
    if (problem.starts_with(start)) about.push_back(problem);
  }
  return about;
}

class BannedSymbolsTest : public testing::Test {
 protected:
  void SetUp() override { ASSERT_OK_AND_ASSIGN(deny_list_, Parsed(kDenyList)); }

  static absl::StatusOr<std::vector<std::string>> FixtureObjects() {
    ASSIGN_OR_RETURN(std::string objects,
                     ReadFileToString(TestArgument("fixture_objects")));
    return SplitList(objects, '\n');
  }

  absl::StatusOr<SymbolReport> CheckWith(const DenyList &list) {
    ASSIGN_OR_RETURN(std::vector<std::string> objects, FixtureObjects());
    return CheckBannedSymbols(runner_, tools_, TestArgument("fixture"), objects,
                              list);
  }

  // Judges the fixture with kDenyList and `line`.
  absl::StatusOr<SymbolReport> CheckFixture(std::string_view line) {
    ASSIGN_OR_RETURN(DenyList list, Parsed(absl::StrCat(kDenyList, line)));
    return CheckWith(list);
  }

  groundrules::ProcessRunner runner_{""};
  ObjectTools tools_ = {.nm = TestArgument("nm"),
                        .objdump = TestArgument("objdump"),
                        .readobj = TestArgument("readobj")};
  DenyList deny_list_;
};

TEST_F(BannedSymbolsTest, AReferenceIsRefusedWithItsRuleAndItsFix) {
  ASSERT_OK_AND_ASSIGN(SymbolReport report, CheckFixture(""));
  EXPECT_THAT(About(report.problems, "realpath"),
              ElementsAre(AllOf(
                  StartsWith("banned symbol realpath referenced by "
                             "tools/banned_symbols/_objs/"),
                  EndsWith(absl::StrCat(": no paths after startup", kFix)))));
  EXPECT_THAT(About(report.problems, "sleep"),
              ElementsAre(HasSubstr("no timers")));
  // Defined by the binary, and referenced by no object.
  EXPECT_THAT(
      About(report.problems, "nftw64"),
      ElementsAre(absl::StrCat(
          "banned symbol nftw64 is in the linked binary but no scanned object "
          "references it (pulled in by the C or C++ runtime): no paths after "
          "startup",
          kFix)));
}

TEST_F(BannedSymbolsTest, TheFixtureIsAProgramThatWorks) {
  std::vector<std::string> argv = {TestArgument("fixture")};
  ASSERT_OK_AND_ASSIGN(groundrules::CommandResult result, runner_.Run(argv));
  EXPECT_EQ(result.exit_code, 0) << result.output;
}

TEST_F(BannedSymbolsTest, AnEmptyListRefusesNothing) {
  ASSERT_OK_AND_ASSIGN(SymbolReport report, CheckWith({}));
  EXPECT_THAT(report.problems, IsEmpty());
}

TEST_F(BannedSymbolsTest, AnAllowLineCoversItsOriginAndSymbolOnly) {
  ASSERT_OK_AND_ASSIGN(SymbolReport report,
                       CheckFixture("allow tools/*/_objs/* realpath | test"));
  EXPECT_THAT(About(report.problems, "realpath"), IsEmpty());
  EXPECT_THAT(About(report.problems, "sleep"), SizeIs(1));
  EXPECT_THAT(report.used, Contains(deny_list_.allows.size()));
  ASSERT_OK_AND_ASSIGN(report, CheckFixture("allow nowhere/* realpath | test"));
  EXPECT_THAT(About(report.problems, "realpath"), SizeIs(1));
  EXPECT_THAT(report.used, Not(Contains(deny_list_.allows.size())));
}

TEST_F(BannedSymbolsTest, WhatNoObjectReferencesIsTheRuntimes) {
  ASSERT_OK_AND_ASSIGN(SymbolReport report,
                       CheckFixture("allow <runtime> nftw64 | test"));
  EXPECT_THAT(About(report.problems, "nftw64"), IsEmpty());
  // Nothing references it, so there is no function for a `via` to match.
  ASSERT_OK_AND_ASSIGN(report,
                       CheckFixture("allow <runtime> nftw64 via * | test"));
  EXPECT_THAT(About(report.problems, "nftw64"), SizeIs(1));
}

TEST_F(BannedSymbolsTest, AViaLineCoversTheFunctionsItNamesOnly) {
  // The fixture's main calls sleep.
  ASSERT_OK_AND_ASSIGN(SymbolReport report,
                       CheckFixture("allow tools/* sleep via main | test"));
  EXPECT_THAT(About(report.problems, "sleep"), IsEmpty());
  EXPECT_THAT(report.used, Contains(deny_list_.allows.size()));
  ASSERT_OK_AND_ASSIGN(report,
                       CheckFixture("allow tools/* sleep via Other* | test"));
  EXPECT_THAT(About(report.problems, "sleep"),
              ElementsAre(HasSubstr(" in main:")));
  EXPECT_THAT(report.used, Not(Contains(deny_list_.allows.size())));
}

TEST_F(BannedSymbolsTest, EachSymbolOfAnObjectHasItsOwnViaLines) {
  ASSERT_OK_AND_ASSIGN(SymbolReport report,
                       CheckFixture("allow tools/* sleep via main | test\n"
                                    "allow tools/* realpath via main | test"));
  EXPECT_THAT(About(report.problems, "sleep"), IsEmpty());
  EXPECT_THAT(About(report.problems, "realpath"), IsEmpty());
}

TEST_F(BannedSymbolsTest, AViaLineDoesNotCoverAReferenceFromData) {
  // Only a variable refers to usleep; main and a variable refer to alarm.
  for (std::string_view symbol : {"usleep", "alarm"}) {
    ASSERT_OK_AND_ASSIGN(
        SymbolReport report,
        CheckFixture(absl::StrCat("allow tools/* ", symbol, " via * | test")));
    EXPECT_THAT(About(report.problems, symbol),
                ElementsAre(HasSubstr(" from data (")));
  }
}

// No proof, and none tried: it starts nm on object files.
TEST_F(BannedSymbolsTest, SeesATimedWaitThatAHeaderDefines) {
  ASSERT_OK_AND_ASSIGN(std::string objects,
                       ReadFileToString(TestArgument("timed_wait_objects")));
  ASSERT_OK_AND_ASSIGN(std::string text,
                       ReadFileToString(TestArgument("no_timers")));
  ASSERT_OK_AND_ASSIGN(DenyList list, Parsed(text));
  ASSERT_OK_AND_ASSIGN(
      SymbolReport report,
      CheckBannedSymbols(runner_, tools_, TestArgument("timed_wait"),
                         SplitList(objects, '\n'), list));
  EXPECT_THAT(
      report.problems,
      ElementsAre(AllOf(StartsWith("banned symbol _ZN4absl"),
                        HasSubstr("CondVar15WaitWithTimeout"),
                        HasSubstr(" referenced by "
                                  "tools/banned_symbols/_objs/timed_wait/"))));
}

// No proof, and none tried: it starts nm on object files.
TEST_F(BannedSymbolsTest, AProgramThatSetsAHandlerOfNewIsSeen) {
  ASSERT_OK_AND_ASSIGN(std::string text,
                       ReadFileToString(TestArgument("no_new_handler")));
  ASSERT_OK_AND_ASSIGN(
      std::string objects,
      ReadFileToString(TestArgument("new_handler_fixture_objects")));
  ASSERT_OK_AND_ASSIGN(DenyList list, Parsed(text));
  ASSERT_OK_AND_ASSIGN(
      SymbolReport report,
      CheckBannedSymbols(runner_, tools_, TestArgument("new_handler_fixture"),
                         SplitList(objects, '\n'), list));
  EXPECT_THAT(
      report.problems,
      ElementsAre(AllOf(StartsWith("banned symbol _ZSt15set_new_handlerPFvvE "),
                        HasSubstr("/new_handler_fixture"))));
}

// Runs the programs of another runner, but not the one after `left` others.
class FailingRunner : public groundrules::CommandRunner {
 public:
  FailingRunner(groundrules::CommandRunner &runner, int left)
      : runner_(runner), left_(left) {}

  absl::StatusOr<groundrules::CommandResult> Run(
      std::span<const std::string> argv) override {
    if (left_-- == 0) {
      return NotFoundErrorBuilder() << "does not start";
    }
    return runner_.Run(argv);
  }

 private:
  groundrules::CommandRunner &runner_;
  int left_;
};

TEST_F(BannedSymbolsTest, AToolThatFailsIsAnError) {
  EXPECT_THAT(CheckBannedSymbols(runner_, tools_, "no/such/binary", {}, {}),
              StatusIs(absl::StatusCode::kInternal, HasSubstr("exit ")));

  // Both runs of nm and of objdump over the object, then nm over the binary.
  constexpr int kPrograms = 5;
  ASSERT_OK_AND_ASSIGN(DenyList list,
                       Parsed("ban sleep | no timers\n"
                              "allow tools/* sleep via main | test"));
  std::string binary = TestArgument("fixture");
  ASSERT_OK_AND_ASSIGN(std::vector<std::string> objects, FixtureObjects());
  for (int left = 0; left < kPrograms; ++left) {
    FailingRunner runner(runner_, left);
    EXPECT_THAT(CheckBannedSymbols(runner, tools_, binary, objects, list),
                StatusIs(absl::StatusCode::kNotFound))
        << left;
  }
  FailingRunner runner(runner_, kPrograms);
  EXPECT_THAT(CheckBannedSymbols(runner, tools_, binary, objects, list),
              IsOk());

  // nm over the binary and the archive, then readobj.
  for (int left : {0, 1, 2}) {
    FailingRunner failing(runner_, left);
    EXPECT_THAT(UnscannedInputs(failing, tools_, binary, objects),
                StatusIs(absl::StatusCode::kNotFound))
        << left;
  }
}

// Every program it runs prints `output`.
class PrintingRunner : public groundrules::CommandRunner {
 public:
  explicit PrintingRunner(std::string output) : output_(std::move(output)) {}

  absl::StatusOr<groundrules::CommandResult> Run(
      std::span<const std::string> /*argv*/) override {
    return groundrules::CommandResult{.exit_code = 0, .output = output_};
  }

 private:
  std::string output_;
};

TEST_F(BannedSymbolsTest, WhatAnObjectReferencesIsNotTheRuntimesToo) {
  // An nm by whose word every file defines and references getenv.
  PrintingRunner runner("getenv T 0 0\n");
  ASSERT_OK_AND_ASSIGN(DenyList list, Parsed("ban getenv | why"));
  std::vector<std::string> objects = {"a.o"};
  ASSERT_OK_AND_ASSIGN(
      SymbolReport report,
      CheckBannedSymbols(runner, tools_, "binary", objects, list));
  EXPECT_THAT(
      report.problems,
      ElementsAre(StartsWith("banned symbol getenv referenced by a.o: why; ")));
}

TEST_F(BannedSymbolsTest, OnlyTheStartOfALineOfNmIsAName) {
  PrintingRunner runner("getenv T 1234 5\n");
  ASSERT_OK_AND_ASSIGN(DenyList list, Parsed("ban 1234 | why"));
  std::vector<std::string> objects = {"a.o"};
  ASSERT_OK_AND_ASSIGN(
      SymbolReport report,
      CheckBannedSymbols(runner, tools_, "binary", objects, list));
  EXPECT_THAT(report.problems, IsEmpty());
}

TEST_F(BannedSymbolsTest, AnUnscannedInputDefinesAStrongSymbolOfTheBinary) {
  // The fixture's object stands for an archive whose code is in the binary.
  ASSERT_OK_AND_ASSIGN(std::vector<std::string> archives, FixtureObjects());
  ASSERT_THAT(archives, SizeIs(1));
  for (const std::string &archive : SplitList(TestArgument("archives"), ' ')) {
    if (archive.ends_with("/libc++experimental.a")) archives.push_back(archive);
  }
  ASSERT_THAT(archives, SizeIs(2));
  ASSERT_OK_AND_ASSIGN(
      std::vector<std::string> inputs,
      UnscannedInputs(runner_, tools_, TestArgument("fixture"), archives));
  EXPECT_THAT(inputs, Contains(OriginOf(archives.front())));
  EXPECT_THAT(inputs, Not(Contains(OriginOf(archives.back()))));
  EXPECT_THAT(inputs, Contains("needed:libc.so.6"));
}

TEST(InputProblemsTest, AnInputWithoutALineAndALineWithoutAnInput) {
  ASSERT_OK_AND_ASSIGN(
      DenyList list,
      Parsed("input llvm_runtime tc/lib/libunwind.a | the unwinder\n"
             "input glibc needed:libc.so.* | glibc\n"));
  EXPECT_THAT(InputProblems({{"tc/lib/libunwind.a", "needed:libc.so.6"}}, list),
              IsEmpty());
  EXPECT_THAT(
      InputProblems({{"tc/lib/libfake.a", "needed:libc.so.6"}}, list),
      ElementsAre(
          StartsWith("tc/lib/libfake.a is linked and in no class; fix: "),
          StartsWith("input line tc/lib/libunwind.a matches nothing")));
}

// No proof, and none tried: it starts nm and readobj on
// object files.
TEST_F(BannedSymbolsTest, ASharedListBansAndAllowsForTheProjectsOwn) {
  DenyList list;
  list.file = "own.txt";
  ASSERT_OK_AND_ASSIGN(DenyList shared, Parsed("ban sleep | no timers\n"
                                               "ban usleep | no timers\n"
                                               "allow * usleep | shared"));
  AddSharedList(shared, list);
  ASSERT_OK_AND_ASSIGN(SymbolReport report, CheckWith(list));
  EXPECT_THAT(report.problems,
              ElementsAre(AllOf(StartsWith("banned symbol sleep "),
                                HasSubstr("an allow line in own.txt"))));
  EXPECT_THAT(list.allows, ElementsAre(Field(&AllowLine::shared, IsTrue())));
}

// No proof, and none tried: the lists are read by regular
// expressions, and crux-llvm has no stand-in for RE2.
TEST(AddSharedListTest, AnInputLineThatMatchesNothingIsNoProblemIfShared) {
  constexpr std::string_view kLines =
      "input runtime a.so | why\ninput runtime b.so | why\n";
  std::vector<std::string> inputs = {"a.so"};
  ASSERT_OK_AND_ASSIGN(DenyList own, Parsed(kLines));
  EXPECT_THAT(InputProblems(inputs, own), SizeIs(1));
  DenyList list;
  AddSharedList(own, list);
  EXPECT_THAT(InputProblems(inputs, list), IsEmpty());
  EXPECT_THAT(InputProblems({{"c.so"}}, list), SizeIs(1));
}

TEST(ParseDenyListTest, AMalformedLineIsAnError) {
  EXPECT_THAT(Parsed("# a comment\n\nban x | y # another\n"), IsOk());
  for (std::string_view line :
       {"ban realpath", "ban realpath |", "| why", "ban a b | why",
        "allow realpath | why", "x | y", "allow a b via | why",
        "allow a b c d | why", "input a | why", "input a b c | why",
        "input a b"}) {
    EXPECT_THAT(Parsed(line),
                StatusIs(absl::StatusCode::kInvalidArgument, HasSubstr(line)));
  }
}

}  // namespace
}  // namespace bedrock
