// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/proof/crux_run.h"

#include <string>
#include <string_view>

#include "absl/status/status_matchers.h"
#include "absl/strings/str_cat.h"
#include "absl/time/time.h"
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

TEST(RunCruxTest, TheProgramsComeFirstOnThePath) {
  ASSERT_OK_AND_ASSIGN(CruxOutput output, RunCrux(RunOf("echo $PATH")));
  EXPECT_THAT(output.text, testing::StartsWith("/first:/second:"));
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
  CruxRun endless = RunOf("exec sleep infinity");
  endless.limit = absl::Seconds(1);
  ASSERT_OK_AND_ASSIGN(CruxOutput limited, RunCrux(endless));
  EXPECT_EQ(limited.status, 137);
  EXPECT_THAT(limited.text, HasSubstr("exit 137\n"));
}

// As when crux-llvm dies while Z3 solves: nothing stops the one left behind,
// here at a FIFO that only this test opens again.
TEST(RunCruxTest, ARunEndsThoughAProgramThatItStartedDoesNot) {
  std::string fifo = absl::StrCat(testing::TempDir(), "/solver.fifo");
  ASSERT_OK_AND_ASSIGN(CruxOutput output,
                       RunCrux(RunOf(absl::StrCat("mkfifo '", fifo, "'; cat '",
                                                  fifo, "' & kill -SEGV $$"))));
  EXPECT_EQ(output.status, 139);
  EXPECT_THAT(WriteStringToFile(fifo, ""), IsOk());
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
