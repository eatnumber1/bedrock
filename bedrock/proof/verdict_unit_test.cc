// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Judge, on canned outputs of crux-llvm: what is a proof, and what is not.
// No proof, none tried: what crux means by a line is written nowhere else, so
// what to prove of Judge would be Judge again.
#include <array>
#include <cstddef>
#include <string>
#include <string_view>

#include "absl/strings/str_cat.h"
#include "absl/strings/str_replace.h"
#include "bedrock/proof/verdict.h"
#include "bedrock/testonly/case_name.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

constexpr char kProof[] =
    "[Crux] Simulating function main\n[Crux] Total paths explored: 4\n"
    "[Crux] Goal status:\n[Crux]   Total: 22\n[Crux]   Proved: 22\n"
    "[Crux]   Disproved: 0\n[Crux]   Incomplete: 0\n[Crux]   Unknown: 0\n"
    "[Crux] Overall status: Valid.\nexit 0\n";

constexpr char kDisproved[] =
    "[Crux] Found counterexample for verification goal\n"
    "[Crux]   fh:0:0: error: in main\n[Crux]   crucible_assert\n"
    "[Crux] Overall status: Invalid.\n[Crux] Total paths explored: 2\n"
    "[Crux]   Total: 14\n[Crux]   Proved: 13\n[Crux]   Disproved: 1\n"
    "[Crux]   Incomplete: 0\n[Crux]   Unknown: 0\nexit 1\n";

struct ModeCase {
  std::string_view name;
  std::string_view mode;
  std::string_view output;
  std::string_view expected;
  bool is_green;
};

class VerdictOfAModeTest : public testing::TestWithParam<ModeCase> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(VerdictOfAModeTest, IsGreenOnlyForWhatItExpects) {
  EXPECT_EQ(
      Judge(GetParam().mode, GetParam().output, GetParam().expected).green,
      GetParam().is_green);
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Cases, VerdictOfAModeTest,
    testing::Values(
        ModeCase{"AProofIsAProof", "valid", kProof, "", true},
        ModeCase{"AProofIsNotEmpty", "empty", kProof, "", false},
        ModeCase{"AProofFindsNothing", "found", kProof, "fh", false},
        ModeCase{"ACanaryFailsTheCheckItExpects", "found", kDisproved, "fh",
                 true},
        ModeCase{"ACanaryNeedsTheCheckItExpects", "found", kDisproved,
                 "verdict", false},
        ModeCase{"ADisproofIsNoProof", "valid", kDisproved, "", false}),
    CaseName());

// What crux prints where it joins the paths: the same, with no count of them.
TEST(VerdictTest, AProofWithThePathsMergedCountsNone) {
  std::string merged =
      absl::StrReplaceAll(kProof, {{"[Crux] Total paths explored: 4\n", ""}});
  EXPECT_TRUE(Judge("merged", merged, "").green);
  EXPECT_FALSE(Judge("valid", merged, "").green);
  EXPECT_FALSE(Judge("merged", kProof, "").green);
  EXPECT_FALSE(Judge("merged", kDisproved, "").green);
  for (std::string_view lost :
       {"Total: 22", "Proved: 22", "exit 0", "Overall status: Valid."}) {
    EXPECT_FALSE(
        Judge("merged", absl::StrReplaceAll(merged, {{lost, ""}}), "").green)
        << lost;
  }
}

TEST(VerdictTest, AGiveUpIsNotAProof) {
  std::string gave_up =
      "[Crux] Simulation timed out! Program might not be fully verified!\n"
      "[Crux] 3 paths remaining not explored\n"
      "[Crux] Overall status: Unknown (incomplete).\nexit 0\n";
  EXPECT_FALSE(Judge("valid", gave_up, "").green);
}

TEST(VerdictTest, AKilledRunIsNotAProof) {
  std::string killed = std::string(kProof);
  constexpr std::string_view kExit = "exit 0";
  killed.replace(killed.find(kExit), kExit.size(), "exit 137");
  EXPECT_FALSE(Judge("valid", killed, "").green);
}

TEST(VerdictTest, AProofWithNoGoalsIsNotAProof) {
  std::string none =
      "[Crux] Total paths explored: 0\n[Crux]   Total: 0\n"
      "[Crux]   Proved: 0\n[Crux]   Disproved: 0\n[Crux]   Incomplete: 0\n"
      "[Crux]   Unknown: 0\n[Crux] Overall status: Valid.\nexit 0\n";
  EXPECT_FALSE(Judge("valid", none, "").green);
  EXPECT_TRUE(Judge("empty", none, "").green);
}

TEST(VerdictTest, AnInternalErrorIsNotAProofNorAFind) {
  std::string crash =
      std::string(kProof) + "[Crux]   internal: error: in decode\n";
  EXPECT_FALSE(Judge("valid", crash, "").green);
  std::string found_crash =
      std::string(kDisproved) + "[Crux]   internal: error: in decode\n";
  EXPECT_FALSE(Judge("found", found_crash, "fh").green);
}

TEST(VerdictTest, AMemoryErrorIsAFindOnlyWhenTheCanaryNamesIt) {
  std::string oob =
      "[Crux] Found counterexample for verification goal\n"
      "[Crux]   internal: error: in proof_memchr\n"
      "[Crux]   Error during memory load\n[Crux] Overall status: Invalid.\n"
      "[Crux]   Total: 3\n[Crux]   Proved: 2\n[Crux]   Disproved: 1\n"
      "[Crux] Total paths explored: 1\nexit 1\n";
  EXPECT_TRUE(Judge("found", oob, "memory").green);
  EXPECT_FALSE(Judge("found", oob, "fh").green);
  EXPECT_FALSE(Judge("valid", oob, "").green);
}

TEST(VerdictTest, AFailedStoreIsAFindOnlyWhenTheCanaryNamesIt) {
  std::string store =
      "[Crux] Found counterexample for verification goal\n"
      "[Crux]   sqlite3.c:95479:59: error: in sqlite3_bind_int64\n"
      "[Crux]   Memory store failed\n[Crux]   Details:\n"
      "[Crux] Overall status: Invalid.\n[Crux]   Total: 3\n"
      "[Crux]   Proved: 2\n[Crux]   Disproved: 1\nexit 1\n";
  EXPECT_TRUE(Judge("found", store, "memory-store").green);
  EXPECT_FALSE(Judge("found", store, "memory").green);
  EXPECT_FALSE(Judge("found", kDisproved, "memory-store").green);
  EXPECT_FALSE(Judge("valid", store, "").green);
}

TEST(VerdictTest, AFunctionWithNoBodyIsAFindOnlyWhenTheCanaryNamesIt) {
  std::string no_body =
      "[Crux] Found counterexample for verification goal\n"
      "[Crux]   internal: error: in main\n"
      "[Crux]   Failed to load function handle\n[Crux]   Details:\n"
      "[Crux]     No implementation or override found for pointer\n"
      "[Crux] Overall status: Invalid.\n[Crux]   Total: 1\n"
      "[Crux]   Proved: 0\n[Crux]   Disproved: 1\nexit 1\n";
  EXPECT_TRUE(Judge("found", no_body, "no-body").green);
  EXPECT_FALSE(Judge("found", no_body, "memory").green);
  EXPECT_FALSE(Judge("found", no_body, "main").green);
  EXPECT_FALSE(Judge("found", kDisproved, "no-body").green);
  EXPECT_FALSE(Judge("merged", no_body, "").green);
}

// No proof: it is about the words that crux prints, which are an input here as
// they are in the other tests of this file. None was tried.
TEST(VerdictTest, ANumberForAnAddressIsAFindOnlyWhenTheCanaryNamesIt) {
  std::string number =
      "[Crux] Found counterexample for verification goal\n"
      "[Crux]   internal: error: in StandIn\n"
      "[Crux]   Undefined comparison between pointer and integer\n"
      "[Crux] Overall status: Invalid.\n[Crux]   Total: 2\n"
      "[Crux]   Proved: 1\n[Crux]   Disproved: 1\nexit 1\n";
  EXPECT_TRUE(Judge("found", number, "address").green);
  EXPECT_FALSE(Judge("found", number, "memory").green);
  EXPECT_FALSE(Judge("found", kDisproved, "address").green);
  EXPECT_FALSE(Judge("merged", number, "").green);
}

TEST(VerdictTest, AStopInsideGtestIsAFindOnlyWhenTheCanaryNamesIt) {
  constexpr std::string_view kCounts =
      "[Crux] Overall status: Invalid.\n[Crux]   Total: 2\n"
      "[Crux]   Proved: 1\n[Crux]   Disproved: 1\nexit 1\n";
  for (std::string_view function :
       {"_ZN7testing8internal11GetTypeNameERKSt9type_info",
        "_ZNK7testing8internal29PredicateFormatterFromMatcherE"}) {
    std::string stop =
        absl::StrCat("[Crux]   internal: error: in ", function, "\n", kCounts);
    EXPECT_TRUE(Judge("found", stop, "gtest").green);
    EXPECT_TRUE(Judge("found", KeepScanned(stop, "gtest"), "gtest").green);
    EXPECT_FALSE(Judge("found", stop, "no-body").green);
    EXPECT_FALSE(Judge("merged", stop, "").green);
  }
  std::string elsewhere =
      absl::StrCat("[Crux]   internal: error: in main\n", kCounts);
  EXPECT_FALSE(Judge("found", elsewhere, "gtest").green);
  EXPECT_FALSE(Judge("found", kDisproved, "gtest").green);
}

TEST(VerdictTest, ABannerWordIsNoFindOfTheCheckItNames) {
  // In crux's own order: the counterexamples, the status, then the banner.
  std::string real = std::string(kDisproved) +
                     "[Crux] Using pointer width: 64 for file x.bc\n";
  EXPECT_FALSE(Judge("found", real, "width").green);
  EXPECT_TRUE(Judge("found", real, "fh").green);
}

TEST(VerdictTest, OnlyAValidProofOfNothingIsAProofOfNothing) {
  std::string nothing =
      "[Crux] Total paths explored: 0\n[Crux]   Total: 0\n"
      "[Crux]   Proved: 0\n[Crux]   Disproved: 0\n"
      "[Crux]   Incomplete: 0\n[Crux]   Unknown: 0\n"
      "[Crux] Overall status: Valid.\nexit 0\n";
  EXPECT_TRUE(Judge("empty", nothing, "").green);
  EXPECT_FALSE(Judge("empty", kDisproved, "").green);
  EXPECT_FALSE(Judge("empty", kProof, "").green);
}

// A canary that prints its whole memory for each find: the lines under the
// memory error are most of the output.
std::string BigMemoryFind() {
  std::string text =
      "[Crux] Using pointer width: 64 for file x.bc\n"
      "[Crux] Found counterexample for verification goal\n"
      "[Crux]   internal: error: in proof_memchr\n"
      "[Crux]   Error during memory load\n";
  constexpr int kPrintedBlocks = 50;
  for (int i = 0; i < kPrintedBlocks; ++i) {
    absl::StrAppend(
        &text, "    0x000000000000", i,
        " memory: a whole allocation's bytes, printed for each find\n");
  }
  text +=
      "[Crux] Overall status: Invalid.\n[Crux]   Total: 3\n"
      "[Crux]   Proved: 2\n[Crux]   Disproved: 1\n"
      "[Crux]   Incomplete: 0\n[Crux]   Unknown: 0\n"
      "[Crux] Total paths explored: 1\nexit 1\n";
  return text;
}

TEST(VerdictTest, KeptLinesGiveTheVerdictOfTheWholeText) {
  std::string whole = BigMemoryFind();
  std::string kept = KeepScanned(whole, "memory");
  constexpr size_t kAtLeastFourTimesShorter = 4;
  EXPECT_LT(kept.size(), whole.size() / kAtLeastFourTimesShorter);
  for (std::string_view what : {"memory", "fh", ""}) {
    for (std::string_view mode : {"found", "valid", "empty"}) {
      Verdict a = Judge(mode, whole, what);
      Verdict b = Judge(mode, kept, what);
      EXPECT_EQ(a.green, b.green) << mode << " " << what;
    }
  }
  EXPECT_TRUE(Judge("found", kept, "memory").green);
  // The same for a check of the harness, a proof and the run that gave up.
  for (std::string_view text :
       {std::string_view(kDisproved), std::string_view(kProof)}) {
    for (std::string_view what : {"fh", "", "memory"}) {
      EXPECT_EQ(Judge("found", text, what).green,
                Judge("found", KeepScanned(text, what), what).green);
      EXPECT_EQ(Judge("valid", text, what).green,
                Judge("valid", KeepScanned(text, what), what).green);
    }
  }
}

TEST(VerdictTest, TheKeptLinesAreTheMemoryErrorAndTheSummaryAlone) {
  std::string kept = KeepScanned(BigMemoryFind(), "memory");
  EXPECT_NE(kept.find("[Crux]   Error during memory load\n"),
            std::string::npos);
  EXPECT_NE(kept.find("[Crux] Overall status: Invalid.\n"), std::string::npos);
  EXPECT_NE(kept.find("exit 1\n"), std::string::npos);
  EXPECT_EQ(kept.find("0x0000"), std::string::npos);
  EXPECT_EQ(kept.find("pointer width"), std::string::npos);
}

TEST(VerdictTest, ARunWithNeitherTheMemoryErrorNorTheSummaryIsNoVerdict) {
  // What a crux that died before it printed anything leaves, kept or not.
  for (std::string_view text :
       {std::string_view(""), std::string_view("exit 1\n"),
        std::string_view("[Crux] banner only\n")}) {
    EXPECT_FALSE(Judge("found", text, "memory").green);
    EXPECT_FALSE(Judge("found", KeepScanned(text, "memory"), "memory").green);
  }
  // The summary without the memory error is no find, and the memory error
  // without the summary is as the tool said it.
  std::string summary_only =
      "[Crux] Overall status: Invalid.\n[Crux]   Disproved: 1\nexit 1\n";
  EXPECT_FALSE(Judge("found", summary_only, "memory").green);
  EXPECT_FALSE(
      Judge("found", KeepScanned(summary_only, "memory"), "memory").green);
}

// As crux 0.12 prints it of a proof that comes to both its ends
// (proof_only/harness_reached_ends.cc).
constexpr char kBothEnds[] =
    "[Crux] Using pointer width: 64 for file ends.bc\n"
    "[Crux] Simulating function proof_ReachedEnds_Both\n"
    "[Crux] Attempting to prove verification conditions.\n"
    "[Crux] Goal status:\n[Crux]   Total: 9\n[Crux]   Proved: 7\n"
    "[Crux]   Disproved: 2\n[Crux]   Incomplete: 0\n[Crux]   Unknown: 0\n"
    "[Crux] Found counterexample for verification goal\n"
    "[Crux]   vacuity-accept:0:0: error: in _ZN4dcfs5CheckEbPKv\n"
    "[Crux]   crucible_assert\n[Crux]\n"
    "[Crux] Found counterexample for verification goal\n"
    "[Crux]   vacuity-refuse:0:0: error: in _ZN4dcfs5CheckEbPKv\n"
    "[Crux]   crucible_assert\n[Crux] Overall status: Invalid.\nexit 1\n";

constexpr auto kAcceptAndRefuse =
    std::to_array<std::string_view>({"vacuity-accept", "vacuity-refuse"});

// Whether the output of kBothEnds is a proof with `old` replaced by `now`.
bool IsProofWith(std::string_view old, std::string_view now) {
  std::string text = absl::StrReplaceAll(kBothEnds, {{old, now}});
  EXPECT_NE(text, kBothEnds) << old;
  return JudgeEnds("merged", text, kAcceptAndRefuse).green;
}

TEST(JudgeEndsTest, AProofComesToEachEndOnce) {
  EXPECT_TRUE(JudgeEnds("merged", kBothEnds, kAcceptAndRefuse).green);
  EXPECT_FALSE(JudgeEnds("valid", kBothEnds, kAcceptAndRefuse).green);
  EXPECT_FALSE(JudgeEnds("found", kBothEnds, kAcceptAndRefuse).green);
  EXPECT_FALSE(Judge("merged", kBothEnds, "").green);
  EXPECT_TRUE(JudgeEnds("valid", kProof, {}).green);
  EXPECT_FALSE(JudgeEnds("valid", kProof, kAcceptAndRefuse).green);
  // Of others than those named, or of one of them twice, it is none.
  constexpr auto kOne = std::to_array<std::string_view>({"vacuity-accept"});
  constexpr auto kTwice =
      std::to_array<std::string_view>({"vacuity-accept", "vacuity-accept"});
  EXPECT_FALSE(JudgeEnds("merged", kBothEnds, kOne).green);
  EXPECT_FALSE(JudgeEnds("merged", kBothEnds, kTwice).green);
  EXPECT_FALSE(IsProofWith("vacuity-refuse", "vacuity-accept"));
  EXPECT_FALSE(IsProofWith("vacuity-refuse", "bound"));
}

// A search that times out is a goal that is neither.
TEST(JudgeEndsTest, EveryOtherGoalIsProved) {
  EXPECT_FALSE(IsProofWith("Total: 9", "Total: 10"));
  EXPECT_FALSE(IsProofWith("Disproved: 2", "Disproved: 3"));
  EXPECT_FALSE(IsProofWith("Unknown: 0", "Unknown: 1"));
  EXPECT_FALSE(IsProofWith("Incomplete: 0", "Incomplete: 1"));
  EXPECT_FALSE(IsProofWith("Total: 9\n[Crux]   Proved: 7",
                           "Total: 2\n[Crux]   Proved: 0"));
}

TEST(JudgeEndsTest, ARunThatDidNotEndAsSuchARunDoesIsNoProof) {
  EXPECT_FALSE(IsProofWith("exit 1", "exit 137"));
  EXPECT_FALSE(IsProofWith("exit 1", "exit 0"));
  EXPECT_FALSE(IsProofWith("[Crux] Overall status: Invalid.\n", ""));
  constexpr std::string_view kStatus = "[Crux] Overall status: Invalid.\n";
  for (std::string_view line :
       {"[Crux] Simulation timed out! Program might not be fully verified!\n",
        "[Crux] 3 paths remaining not explored\n",
        "[Crux]   internal: error: in decode\n",
        "[Crux]   Error during memory load\n"}) {
    EXPECT_FALSE(IsProofWith(kStatus, absl::StrCat(line, kStatus))) << line;
  }
}

TEST(VerdictTest, AnUnknownModeIsNeverGreen) {
  EXPECT_FALSE(Judge("surely", kProof, "").green);
}

}  // namespace
}  // namespace bedrock
