// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/proof/crux_run.h"

#include <string>
#include <string_view>

#include "absl/strings/str_cat.h"
#include "absl/time/time.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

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
       {"echo said; exec sleep infinity",
        "trap '' TERM; echo said; while true; do sleep 1; done"}) {
    CruxRun endless = RunOf(script);
    endless.limit = absl::Seconds(1);
    ASSERT_OK_AND_ASSIGN(CruxOutput limited, RunCrux(endless));
    EXPECT_EQ(limited.status, 137);
    EXPECT_EQ(limited.text, "said\nexit 137\n");
  }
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
  EXPECT_THAT(output.measure,
              MatchesRegex("maxrss_kb [0-9]+ user_s [0-9.]+ wall_s [0-9.]+\n"));
}

}  // namespace
}  // namespace bedrock
