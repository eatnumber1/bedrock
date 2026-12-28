// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Finds tests that may be duplicates of others, by hand (README.md): prints
// `SHARE TEST IN` for each pair of tests where IN runs at least --least of the
// code that TEST runs (reached_code.h). With --program, the tests are the cases
// of that googletest program (case_runs.h). With --targets, the variants of one
// test (variants.h) come last, after `# variant`. With --pairs, plants mistakes
// in the checkout --tree and says for each pair whether TEST caught one that IN
// missed (planted_mistakes.h); the words are the command that runs the tests.
//
// The exit code is 0 for an answer and 2 for none.
#include <cstddef>
#include <cstdio>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/flags/flag.h"
#include "absl/flags/parse.h"
#include "absl/flags/usage.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_format.h"
#include "bedrock/environment.h"
#include "bedrock/whole_file.h"
#include "tools/test_similarity/case_runs.h"
#include "tools/test_similarity/planted_mistakes.h"
#include "tools/test_similarity/reached_code.h"
#include "tools/test_similarity/variants.h"
#include "weakens/process_runner.h"

constexpr char kUsage[] =
    "usage: test_similarity --testlogs=DIR --code=PREFIX,... [--least=SHARE] "
    "[--smallest=N] [--targets=FILE] [--program=FILE --scratch=DIR "
    "[--jobs=N]] [--pairs=FILE --mistakes=FILE --tree=DIR [--limit=N] -- "
    "BAZEL test [FLAG...]]\n";

// The defaults. chosen: at 0.95 the first ranking of dircachefs's 128 guest
// tests had 42 tests, a list that one can read.
constexpr double kLeast = 0.95;
// chosen: such small tests ran little more than the program's start.
constexpr size_t kSmallest = 500;
// chosen: about a quarter of an hour for dircachefs.
constexpr int kLimit = 20;
// chosen: the processors of a small machine.
constexpr int kJobs = 4;

// NOLINTBEGIN(misc-use-internal-linkage): the flag objects ABSL_FLAG defines
// are looked up by name from other translation units
// (absl::FindCommandLineFlag).
ABSL_FLAG(std::string, testlogs, "bazel-testlogs",
          "Where `bazel coverage` left the tests' coverage.dat files.");
ABSL_FLAG(std::vector<std::string>, code, {},
          "The product's code: the beginnings of its files' paths.");
ABSL_FLAG(double, least, kLeast, "The least share of a pair that is printed.");
ABSL_FLAG(size_t, smallest, kSmallest,
          "Leave out a test that runs fewer lines and sides of branches: "
          "nearly any other test has so few.");
ABSL_FLAG(std::string, targets, "", "Two queries of Bazel (README.md).");
ABSL_FLAG(std::string, program, "", "Compare this program's test cases.");
ABSL_FLAG(std::string, scratch, "", "A directory for what --program makes.");
ABSL_FLAG(int, jobs, kJobs, "How many cases of --program run at once.");
ABSL_FLAG(std::string, llvm_cov, "", "LLVM's llvm-cov.");
ABSL_FLAG(std::string, llvm_profdata, "", "LLVM's llvm-profdata.");
ABSL_FLAG(std::string, pairs, "", "The pairs to try, one `TEST IN` on a line.");
ABSL_FLAG(std::string, mistakes, "",
          "The mistakes to plant, as dircachefs's `mutate generate` writes.");
ABSL_FLAG(std::string, tree, "",
          "A clean checkout to plant them in, which nobody else uses.");
ABSL_FLAG(int, limit, kLimit, "The most mistakes to plant.");
// NOLINTEND(misc-use-internal-linkage)

namespace {

// What each case of --program ran. Names those that failed.
absl::StatusOr<bedrock::ReachedByTest> ReadCases() {
  ASSIGN_OR_RETURN(
      bedrock::CaseRuns runs,
      bedrock::RunCases({.program = absl::GetFlag(FLAGS_program),
                         .llvm_profdata = absl::GetFlag(FLAGS_llvm_profdata),
                         .llvm_cov = absl::GetFlag(FLAGS_llvm_cov),
                         .scratch = absl::GetFlag(FLAGS_scratch),
                         .jobs = absl::GetFlag(FLAGS_jobs)},
                        absl::GetFlag(FLAGS_code),
                        absl::GetFlag(FLAGS_smallest)));
  for (const std::string &name : runs.failed) {
    absl::FPrintF(stderr, "left out, as it failed here: %s\n", name);
  }
  return std::move(runs.reached);
}

absl::Status PrintRanking() {
  ASSIGN_OR_RETURN(bedrock::ReachedByTest reached,
                   absl::GetFlag(FLAGS_program).empty()
                       ? bedrock::ReadTestLogs(absl::GetFlag(FLAGS_testlogs),
                                               absl::GetFlag(FLAGS_code),
                                               absl::GetFlag(FLAGS_smallest))
                       : ReadCases());
  std::vector<bedrock::Containment> pairs =
      bedrock::RankContainments(reached, absl::GetFlag(FLAGS_least));
  std::vector<bedrock::Containment> variants;
  std::string left_out;
  if (std::string targets = absl::GetFlag(FLAGS_targets); !targets.empty()) {
    ASSIGN_OR_RETURN(std::string queries, bedrock::ReadFileToString(targets));
    ASSIGN_OR_RETURN(bedrock::TestOrigins origins,
                     bedrock::ParseOrigins(queries));
    std::erase_if(pairs, [&](const bedrock::Containment &pair) {
      if (!bedrock::AreVariants(origins, pair.test, pair.in)) return false;
      variants.push_back(pair);
      return true;
    });
    left_out =
        absl::StrFormat(", %d pairs of variants left out", variants.size());
  }
  absl::PrintF("# %d tests%s\n", reached.size(), left_out);
  for (const bedrock::Containment &pair : pairs) {
    absl::PrintF("%.3f %s %s\n", pair.share, pair.test, pair.in);
  }
  for (const bedrock::Containment &pair : variants) {
    absl::PrintF("# variant %.3f %s %s\n", pair.share, pair.test, pair.in);
  }
  return absl::OkStatus();
}

absl::Status PrintVerdicts(const std::vector<std::string> &bazel_test) {
  ASSIGN_OR_RETURN(std::string pairs_text,
                   bedrock::ReadFileToString(absl::GetFlag(FLAGS_pairs)));
  ASSIGN_OR_RETURN(std::vector<bedrock::TestPair> pairs,
                   bedrock::ParsePairs(pairs_text));
  ASSIGN_OR_RETURN(std::string mistakes_text,
                   bedrock::ReadFileToString(absl::GetFlag(FLAGS_mistakes)));
  ASSIGN_OR_RETURN(std::vector<bedrock::PlantedMistake> mistakes,
                   bedrock::ParseMistakes(mistakes_text));
  ASSIGN_OR_RETURN(bedrock::ReachedByTest reached,
                   bedrock::ReadTestLogs(absl::GetFlag(FLAGS_testlogs),
                                         absl::GetFlag(FLAGS_code),
                                         /*least=*/0));
  ASSIGN_OR_RETURN(auto environment, bedrock::ReadEnvironment());
  std::string tree = absl::GetFlag(FLAGS_tree);
  groundrules::ProcessRunner runner(environment["PATH"], tree);
  ASSIGN_OR_RETURN(
      std::vector<bedrock::PairVerdict> verdicts,
      bedrock::JudgePairs(runner,
                          {.tree = tree,
                           .bazel_test = bazel_test,
                           .limit = absl::GetFlag(FLAGS_limit)},
                          pairs, mistakes, reached, [](std::string_view line) {
                            absl::FPrintF(stderr, "%s\n", line);
                          }));
  for (const bedrock::PairVerdict &verdict : verdicts) {
    absl::PrintF("%s %s: ", verdict.pair.test, verdict.pair.in);
    if (verdict.only_test.empty()) {
      absl::PrintF("the first caught nothing alone");
    } else {
      absl::PrintF("only the first caught %s", verdict.only_test);
    }
    absl::PrintF(" (both caught %d, only the second %d, neither %d)\n",
                 verdict.both, verdict.only_in, verdict.neither);
  }
  return absl::OkStatus();
}

}  // namespace

// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc can escape.
int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  absl::SetProgramUsageMessage(kUsage);
  std::vector<std::string> bazel_test;
  for (std::string_view word : absl::ParseCommandLine(argc, argv)) {
    bazel_test.emplace_back(word);
  }
  // The first is the program's own name.
  bazel_test.erase(bazel_test.begin());
  bool plant = !absl::GetFlag(FLAGS_pairs).empty();
  bool cases = !absl::GetFlag(FLAGS_program).empty();
  if (absl::GetFlag(FLAGS_code).empty() ||
      cases == absl::GetFlag(FLAGS_scratch).empty() || (cases && plant) ||
      absl::GetFlag(FLAGS_jobs) < 1 || plant == bazel_test.empty() ||
      plant == absl::GetFlag(FLAGS_tree).empty()) {
    absl::FPrintF(stderr, "%s", kUsage);
    return 2;
  }
  absl::Status status = plant ? PrintVerdicts(bazel_test) : PrintRanking();
  if (!status.ok()) {
    absl::FPrintF(stderr, "test_similarity: %s\n", status.ToString());
    return 2;
  }
  return 0;
}
