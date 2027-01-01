// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// No proof was tried: the claim is what two programs do that run at one time,
// and what the kernel does to them (fork, execv, signals, the end of a process).
// crux-llvm runs one function of one process and has no threads, and a stand-in
// for a program that is started would be the claim itself. That Z3 takes an
// option is a claim on Z3.
#include "bedrock/proof/crux_run.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/time/time.h"
#include "bedrock/subprocess.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::testing::HasSubstr;
using ::testing::MatchesRegex;
using ::testing::Not;

// A run of `script` in place of crux-llvm.
CruxRun RunOf(std::string_view script) {
  return {.argv = {"/bin/sh", "-c", std::string(script)},
          .limit = absl::Minutes(1),
          .programs = {"/first/llvm-link", "/second/z3"},
          .scratch = absl::StrCat(testing::TempDir(), "/scratch")};
}

TEST(RunCruxTest, TheTextIsBothOutputsAndTheStatus) {
  ASSERT_OK_AND_ASSIGN(CruxOutput output,
                       RunCrux(RunOf("echo out; echo err >&2; exit 1")));
  EXPECT_EQ(output.text, "out\nerr\nexit 1\n");
  EXPECT_EQ(output.status, 1);
}

// crux-llvm flushes its summary at every 8 KiB, wherever a line is then, and
// writes its status between two of them.
TEST(RunCruxTest, AStatusDoesNotCutALineOfTheSummary) {
  ASSERT_OK_AND_ASSIGN(
      CruxOutput output,
      RunCrux(RunOf("printf '[Crux]   Dis'; echo '[Crux] Overall status: "
                    "Invalid.' >&2; printf 'proved: 1'")));
  EXPECT_EQ(output.text,
            "[Crux]   Disproved: 1\n[Crux] Overall status: Invalid.\n"
            "exit 0\n");
}

TEST(RunCruxTest, TheProgramsComeFirstOnThePath) {
  ASSERT_OK_AND_ASSIGN(CruxOutput output, RunCrux(RunOf("echo $PATH")));
  EXPECT_THAT(output.text, testing::StartsWith("/first:/second:"));
}

// crux-llvm starts them in another directory.
TEST(RunCruxTest, ARelativePathIsMadeAbsolute) {
  CruxRun run = RunOf("cd /; echo $PATH; cd $BLDDIR");
  run.programs = {"tools/z3"};
  run.scratch = "relative_scratch";
  ASSERT_OK_AND_ASSIGN(CruxOutput output, RunCrux(run));
  EXPECT_THAT(output.text, HasSubstr("/tools:"));
  EXPECT_THAT(output.text, testing::StartsWith("/"));
  EXPECT_EQ(output.status, 0);
}

TEST(RunCruxTest, ThePlaceToBuildIsThere) {
  ASSERT_OK_AND_ASSIGN(CruxOutput output, RunCrux(RunOf("cd $BLDDIR")));
  EXPECT_EQ(output.text, "exit 0\n");
}

// Else crux-llvm dies at the first character of its text that is not ASCII, and
// the verdict lacks the rest.
TEST(RunCruxTest, TheTextMayBeUtf8) {
  ASSERT_OK_AND_ASSIGN(CruxOutput output, RunCrux(RunOf("locale charmap")));
  EXPECT_EQ(output.text, "UTF-8\nexit 0\n");
}

// No verdict: the program that ends by a signal, and the one at its limit.
TEST(RunCruxTest, ASignalIsAStatusOf128AndMore) {
  ASSERT_OK_AND_ASSIGN(CruxOutput killed, RunCrux(RunOf("kill -SEGV $$")));
  EXPECT_EQ(killed.status, 139);
  for (std::string_view script :
       {"echo said; while true; do :; done",
        "trap '' TERM; echo said; while true; do :; done",
        "echo said; exec 2>/dev/null; "
        "sh -c 'while true; do :; done'; exit $?"}) {
    CruxRun endless = RunOf(script);
    endless.limit = absl::Seconds(1);
    ASSERT_OK_AND_ASSIGN(CruxOutput limited, RunCrux(endless));
    EXPECT_EQ(limited.status, 137);
    EXPECT_EQ(limited.text, "said\nexit 137\n");
  }
}

TEST(RunCruxTest, TimeAsleepDoesNotCountAgainstTheLimit) {
  // The sleep crosses the old wall limit with almost no CPU time.
  CruxRun run = RunOf("sleep 2; echo awake");
  run.limit = absl::Seconds(1);
  ASSERT_OK_AND_ASSIGN(CruxOutput output, RunCrux(run));
  EXPECT_EQ(output.status, 0);
  EXPECT_EQ(output.text, "awake\nexit 0\n");
}

// As when crux-llvm dies while Z3 solves.
TEST(RunCruxTest, WhatTheProgramStartedEndsWithIt) {
  ASSERT_OK_AND_ASSIGN(CruxOutput output,
                       RunCrux(RunOf("sleep infinity & kill -SEGV $$")));
  EXPECT_EQ(output.status, 139);
}

TEST(RunCruxTest, OnlyWhatTheVerdictReadsIsKept) {
  CruxRun run = RunOf("echo '[Crux]   Total: 3'; echo the whole memory");
  run.keep = "memory";
  ASSERT_OK_AND_ASSIGN(CruxOutput output, RunCrux(run));
  EXPECT_THAT(output.text, HasSubstr("Total: 3"));
  EXPECT_THAT(output.text, HasSubstr("exit 0"));
  EXPECT_THAT(output.text, Not(HasSubstr("the whole memory")));
}

TEST(RunCruxTest, TheMeasureIsBesideTheText) {
  ASSERT_OK_AND_ASSIGN(CruxOutput output, RunCrux(RunOf("true")));
  EXPECT_THAT(
      output.measure,
      MatchesRegex("maxrss_kb [0-9]+ user_s [0-9.]+ wall_s [0-9.]+ try 1\n"));
}

// No proof, none tried: strings of any length and a hash map, in Abseil's
// parsers, which have no stand-ins.
TEST(CruxRunOfTest, ReadsTheArgumentsOfTheProgram) {
  std::vector<std::string> args = {"--programs=/a/z3,/b/yices",
                                   "--limit=2m",
                                   "--output=/c/out",
                                   "--keep=no-body",
                                   "--second_after=10s",
                                   "--seeded_z3=/s",
                                   "--z3=/a/z3",
                                   "--",
                                   "/crux",
                                   "--fail-fast"};
  ASSERT_OK_AND_ASSIGN(CruxRun run, CruxRunOf(args));
  EXPECT_THAT(run.argv, testing::ElementsAre("/crux", "--fail-fast"));
  EXPECT_THAT(run.programs, testing::ElementsAre("/a/z3", "/b/yices"));
  EXPECT_EQ(run.limit, absl::Minutes(2));
  EXPECT_EQ(run.scratch, "/c/out.build");
  EXPECT_EQ(run.keep, "no-body");
  if (!run.second) FAIL() << "no second try";
  EXPECT_EQ(run.second->after, absl::Seconds(10));
  EXPECT_EQ(run.second->seeded_z3, "/s");
  EXPECT_EQ(run.second->z3, "/a/z3");

  args = {"--limit=2m", "--", "/crux"};
  ASSERT_OK_AND_ASSIGN(run, CruxRunOf(args));
  EXPECT_FALSE(run.second.has_value());
}

// No proof, none tried: as above.
TEST(CruxRunOfTest, RefusesWhatItCannotRun) {
  for (const std::vector<std::string> &args :
       std::vector<std::vector<std::string>>{
           {"--limit=2m", "--"},
           {"--limit=two", "--", "/crux"},
           {"--limit=2m", "--second_after=two", "--", "/crux"},
           {"--unknown=1", "--", "/crux"}}) {
    EXPECT_THAT(CruxRunOf(args),
                ::absl_testing::StatusIs(absl::StatusCode::kInvalidArgument))
        << args.front();
  }
}

// A run whose first try is `first` and whose second is `second`, which starts
// after `after`.
CruxRun TwoTries(std::string_view first, std::string_view second,
                 absl::Duration after) {
  CruxRun run = RunOf(absl::StrCat(
      "if [ \"$(cat \"${PATH%%:*}/crux_run_z3_option\")\" != ",
      "smt.random_seed=1 ]; then ", first, "; else ", second, "; fi"));
  run.second =
      SecondTry{.after = after, .seeded_z3 = "/seeded/z3", .z3 = "/second/z3"};
  return run;
}

// What crux-llvm says when it has a verdict, and a script that says it.
constexpr std::string_view kDisproved = "[Crux] Overall status: Invalid.\n";
constexpr std::string_view kDisprove =
    "echo '[Crux] Overall status: Invalid.'; exit 1";
constexpr std::string_view kProved = "[Crux] Overall status: Valid.\n";
constexpr std::string_view kProve = "echo '[Crux] Overall status: Valid.'";

// Where one try writes for the other.
std::string FreshFile(std::string_view name) {
  std::string path = absl::StrCat(testing::TempDir(), "/", name);
  RemoveAll(path);
  return path;
}

// Says which Z3 a try has, by which program, and with which option.
constexpr std::string_view kSayZ3 =
    "dir=${PATH%%:*}; echo $(cat \"$dir/crux_run_z3\") $(readlink \"$dir/z3\") "
    "$(cat \"$dir/crux_run_z3_option\")";

TEST(RunCruxTest, ARunThatEndsInTimeHasOneTry) {
  ASSERT_OK_AND_ASSIGN(
      CruxOutput output,
      RunCrux(TwoTries(kSayZ3, "echo second", absl::Minutes(1))));
  EXPECT_EQ(output.text,
            absl::StrCat("/second/z3 /seeded/z3 ", kFirstOption, "\nexit 0\n"));
  EXPECT_THAT(output.measure, HasSubstr(" try 1\n"));
}

TEST(RunCruxTest, ASecondTryAnswersForAFirstThatDoesNot) {
  std::string left = FreshFile("left");
  ASSERT_OK_AND_ASSIGN(
      CruxOutput output,
      RunCrux(TwoTries(
          absl::StrCat("sleep infinity & echo $! > ", left, "; wait"),
          absl::StrCat("until [ -s ", left, " ]; do sleep 0.1; done; ",
                       kSayZ3, "; ", kDisprove),
          absl::ZeroDuration())));
  EXPECT_EQ(output.text,
            absl::StrCat("/second/z3 /seeded/z3 ", kSecondOption, "\n",
                         kDisproved, "exit 1\n"));
  EXPECT_EQ(output.status, 1);
  EXPECT_THAT(output.measure, HasSubstr(" try 2\n"));
  // The first is stopped, with what it started.
  ASSERT_OK_AND_ASSIGN(
      CruxOutput after,
      RunCrux(RunOf(absl::StrCat("while kill -0 $(cat ", left,
                                 "); do sleep 0.1; done 2>/dev/null"))));
  EXPECT_EQ(after.status, 0);
}

TEST(RunCruxTest, TheFirstTryGoesOnBesideTheSecond) {
  std::string started = FreshFile("started");
  ASSERT_OK_AND_ASSIGN(
      CruxOutput output,
      RunCrux(
          TwoTries(absl::StrCat("until [ -e ", started,
                                " ]; do sleep 0.1; done; ", kProve),
                   absl::StrCat("echo > ", started, "; exec sleep infinity"),
                   absl::ZeroDuration())));
  EXPECT_EQ(output.text, absl::StrCat(kProved, "exit 0\n"));
  EXPECT_THAT(output.measure, HasSubstr(" try 1\n"));
}

// A try that is killed, even once it has a verdict, and one whose Z3 dies,
// which crux-llvm ends with the status of a goal that is disproved.
TEST(RunCruxTest, ATryWithoutAVerdictAnswersNothing) {
  for (std::string_view end :
       {"echo '[Crux] Overall status: Valid.'; kill -SEGV $$",
        "echo RunawaySolverTimeout; exit 1",
        "echo '[Crux] Overall status: Unknown.'; exit 1"}) {
    SCOPED_TRACE(end);
    std::string dying = FreshFile("dying");
    ASSERT_OK_AND_ASSIGN(
        CruxOutput output,
        RunCrux(TwoTries(
            absl::StrCat("until [ -s ", dying,
                         " ]; do sleep 0.1; done; while kill -0 ", "$(cat ",
                         dying, ") 2>/dev/null; do sleep 0.1; done; ",
                         "sleep 1; ", kProve),
            absl::StrCat("echo $$ > ", dying, "; ", end),
            absl::ZeroDuration())));
    EXPECT_EQ(output.text, absl::StrCat(kProved, "exit 0\n"));
    EXPECT_THAT(output.measure, HasSubstr(" try 1\n"));
  }
}

TEST(RunCruxTest, TheLimitIsThatOfBothTries) {
  // The second starts a second later and still gets two CPU seconds.
  CruxRun endless = TwoTries(
      "echo first; while true; do :; done",
      absl::StrCat("if [ \"$(ulimit -t)\" != 2 ]; then ", kDisprove,
                   "; fi; while true; do :; done"),
      absl::Seconds(1));
  endless.limit = absl::Seconds(2);
  ASSERT_OK_AND_ASSIGN(CruxOutput output, RunCrux(endless));
  EXPECT_EQ(output.text, "first\nexit 137\n");
  EXPECT_EQ(output.status, 137);
}

TEST(RunCruxTest, RefusesAnInvalidCpuLimit) {
  for (absl::Duration limit : {-absl::Seconds(1), absl::InfiniteDuration()}) {
    CruxRun run = RunOf("true");
    run.limit = limit;
    EXPECT_THAT(
        RunCrux(run),
        ::absl_testing::StatusIs(absl::StatusCode::kInvalidArgument));
  }
}

// Each try has a place to build of its own.
TEST(RunCruxTest, ATryWithoutAPlaceToBuildIsAnError) {
  std::string file = FreshFile("file");
  ASSERT_THAT(WriteStringToFile(file, ""), IsOk());
  CruxRun first = TwoTries("true", "true", absl::Minutes(1));
  first.scratch = absl::StrCat(file, "/scratch");
  EXPECT_FALSE(RunCrux(first).ok());

  CruxRun second = TwoTries("true", "true", absl::Minutes(1));
  second.scratch = FreshFile("with_a_file");
  ASSERT_THAT(WriteStringToFile(absl::StrCat(second.scratch, ".second"), ""), IsOk());
  EXPECT_FALSE(RunCrux(second).ok());
}

// Then a relative path cannot be made absolute.
TEST(RunCruxTest, ADirectoryThatIsGoneIsAnError) {
  ASSERT_OK_AND_ASSIGN(std::string before, syscalls::getcwd());
  std::string gone = FreshFile("gone");
  ASSERT_THAT(MakeDirectory(gone), IsOk());
  ASSERT_THAT(syscalls::chdir(gone), IsOk());
  RemoveAll(gone);
  CruxRun two = TwoTries("true", "true", absl::Minutes(1));
  two.programs = {"tools/z3"};
  CruxRun one = RunOf("true");
  one.programs = two.programs;
  EXPECT_FALSE(RunCrux(two).ok());
  EXPECT_FALSE(RunCrux(one).ok());
  ASSERT_THAT(syscalls::chdir(before), IsOk());
}

// What crux-llvm starts as Z3 in a run with a second try.
constexpr std::string_view kSeededZ3 = "bedrock/proof/seeded_z3";

// As crux-llvm starts it.
std::vector<std::string> Z3Arguments() { return {"z3", "-smt2", "-in"}; }

// A directory in which seeded_z3 is started as z3, with the files crux_run
// writes of the real Z3 and of its option; nullopt leaves a file out.
std::string Z3Directory(std::optional<std::string_view> z3,
                        std::optional<std::string_view> option) {
  std::string directory = FreshFile("seeded");
  EXPECT_THAT(MakeDirectory(directory), IsOk());
  if (z3.has_value()) {
    EXPECT_THAT(
        WriteStringToFile(absl::StrCat(directory, "/crux_run_z3"), *z3),
        IsOk());
  }
  if (option.has_value()) {
    EXPECT_THAT(
        WriteStringToFile(absl::StrCat(directory, "/crux_run_z3_option"),
                          *option),
        IsOk());
  }
  absl::StatusOr<std::string> seeded = syscalls::realpath(kSeededZ3);
  EXPECT_THAT(seeded, ::absl_testing::IsOk());
  if (seeded.ok()) {
    EXPECT_THAT(syscalls::symlink(*seeded, absl::StrCat(directory, "/z3")),
                IsOk());
  }
  return directory;
}

TEST(SeededZ3Test, ItGivesZ3TheOptionAndItsOwnArguments) {
  std::string directory = Z3Directory("/bin/echo", "an.option=1");
  std::string program = absl::StrCat(directory, "/z3");
  std::vector<std::pair<std::string, std::string>> environment = {
      {"PATH", directory}};
  ASSERT_OK_AND_ASSIGN(
      ProgramRun run,
      RunProgram(program, Z3Arguments(), Capture::kStdout,
                 {.environment = environment}));
  EXPECT_EQ(run.output, "an.option=1 -smt2 -in\n");
}

// A start of seeded_z3 that cannot become a Z3, and what it then says.
struct BrokenStart {
  std::string_view why;
  std::optional<std::string_view> z3 = "/no/such/z3";
  std::optional<std::string_view> option = "an.option=1";
  std::string argv0 = "z3";
  // What it has of an environment beyond the test's; if nothing, it has
  // none at all, and so no PATH.
  std::vector<std::pair<std::string, std::string>> environment = {};
  // Where it starts; empty for where the test is.
  std::string directory = {};
};

TEST(SeededZ3Test, WithoutAZ3ItSaysSo) {
  std::string seeded = absl::StrCat(testing::TempDir(), "/seeded");
  std::vector<std::pair<std::string, std::string>> on_path = {{"PATH", seeded}};
  ASSERT_OK_AND_ASSIGN(std::string before, syscalls::getcwd());
  std::string gone = FreshFile("gone");
  for (const BrokenStart &broken : std::vector<BrokenStart>{
           {.why = "PATH is not set"},
           {.why = "z3 is not on PATH",
            .environment = {{"PATH", "/nonexistent"}}},
           {.why = "seeded/crux_run_z3",
            .z3 = std::nullopt,
            .environment = on_path},
           {.why = "crux_run_z3 is empty", .z3 = "", .environment = on_path},
           {.why = "seeded/crux_run_z3_option",
            .option = std::nullopt,
            .environment = on_path},
           {.why = "crux_run_z3_option is empty",
            .option = "",
            .environment = on_path},
           // Each way to the directory finds the files, and so the Z3 that
           // they name, which is not there.
           {.why = "/no/such/z3", .environment = on_path},
           {.why = "/no/such/z3",
            .argv0 = absl::StrCat(seeded, "/z3"),
            .environment = on_path},
           {.why = "/no/such/z3",
            .argv0 = "./z3",
            .environment = on_path,
            .directory = seeded},
           {.why = "/no/such/z3",
            .environment = {{"PATH", ""}},
            .directory = seeded},
           {.why = "/no/such/z3",
            .environment = {{"PATH", "seeded"}},
            .directory = testing::TempDir()},
           // In a directory that is gone a relative one has no full name.
           {.why = "getcwd",
            .argv0 = "./z3",
            .environment = on_path,
            .directory = gone},
           {.why = "getcwd",
            .environment = {{"PATH", "../seeded"}},
            .directory = gone},
       }) {
    SCOPED_TRACE(broken.why);
    std::string program =
        absl::StrCat(Z3Directory(broken.z3, broken.option), "/z3");
    std::vector<std::string> arguments = {broken.argv0, "-smt2", "-in"};
    if (!broken.directory.empty()) {
      if (broken.directory == gone) {
        ASSERT_THAT(MakeDirectory(gone), IsOk());
      }
      ASSERT_THAT(syscalls::chdir(broken.directory), IsOk());
      if (broken.directory == gone) RemoveAll(gone);
    }
    ASSERT_OK_AND_ASSIGN(
        ProgramRun run,
        RunProgram(program, arguments, Capture::kOutput,
                   {.environment = broken.environment,
                    .replace_environment = broken.environment.empty()}));
    ASSERT_THAT(syscalls::chdir(before), IsOk());
    EXPECT_THAT(run.output, HasSubstr(broken.why));
    EXPECT_NE(run.wait_status, 0);
  }
}

TEST(SeededZ3Test, Z3TakesTheOptions) {
  for (std::string_view option : {kFirstOption, kSecondOption}) {
    SCOPED_TRACE(option);
    std::string directory = Z3Directory(Z3_PATH, option);
    std::string program = absl::StrCat(directory, "/z3");
    std::vector<std::pair<std::string, std::string>> environment = {
        {"PATH", directory}};
    ASSERT_OK_AND_ASSIGN(
        ProgramRun run,
        RunProgram(program, Z3Arguments(), Capture::kOutput,
                   {.environment = environment, .input = "(check-sat)\n"}));
    EXPECT_EQ(run.output, "sat\n");
    EXPECT_EQ(run.wait_status, 0);
  }
}

}  // namespace
}  // namespace bedrock
