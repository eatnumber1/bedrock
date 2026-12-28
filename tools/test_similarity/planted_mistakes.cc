// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/test_similarity/planted_mistakes.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/functional/function_ref.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/strings/str_split.h"
#include "bedrock/status.h"
#include "bedrock/whole_file.h"
#include "simdjson.h"
#include "tools/test_similarity/reached_code.h"
#include "weakens/command_runner.h"

namespace bedrock {
namespace {

using Outcomes = absl::btree_map<std::string, TestOutcome>;

// The member `name` of `mistake`.
template <typename Value>
absl::StatusOr<Value> Member(simdjson::dom::element mistake,
                             std::string_view name) {
  Value value;
  if (mistake.at_key(name).get(value) != simdjson::SUCCESS) {
    return InvalidArgumentErrorBuilder() << "no usable '" << name << "'";
  }
  return value;
}

absl::StatusOr<PlantedMistake> ParseMistake(simdjson::dom::element mistake) {
  ASSIGN_OR_RETURN(int64_t line, Member<int64_t>(mistake, "line"));
  ASSIGN_OR_RETURN(uint64_t start, Member<uint64_t>(mistake, "start"));
  ASSIGN_OR_RETURN(uint64_t end, Member<uint64_t>(mistake, "end"));
  using Text = std::string_view;
  ASSIGN_OR_RETURN(Text file, Member<Text>(mistake, "file"));
  ASSIGN_OR_RETURN(Text function, Member<Text>(mistake, "function"));
  ASSIGN_OR_RETURN(Text op, Member<Text>(mistake, "op"));
  ASSIGN_OR_RETURN(Text replacement, Member<Text>(mistake, "replacement"));
  return PlantedMistake{
      .file = std::string(file),
      .line = line,
      .start = start,
      .end = end,
      .replacement = std::string(replacement),
      .what = absl::StrCat(file, ":", line, " (", function, ") ", op)};
}

// One run of `bazel test` on `tests`, which adds `flag` unless it is empty.
absl::StatusOr<Outcomes> RunTests(groundrules::CommandRunner &runner,
                                  const PlantOptions &options,
                                  const absl::btree_set<std::string> &tests,
                                  std::string_view flag) {
  std::vector<std::string> command = options.bazel_test;
  // Every test runs to its end, whichever fails, and a line says how each did.
  command.insert(command.end(), {"--keep_going", "--test_output=summary",
                                 "--test_summary=short", "--color=no"});
  if (!flag.empty()) command.emplace_back(flag);
  command.emplace_back("--");
  command.insert(command.end(), tests.begin(), tests.end());
  ASSIGN_OR_RETURN(groundrules::CommandResult result, runner.Run(command));
  Outcomes said = ParseOutcomes(result.output);
  Outcomes outcomes;
  for (const std::string &test : tests) {
    auto found = said.find(test);
    outcomes[test] =
        found == said.end() ? TestOutcome::kUnknown : found->second;
  }
  return outcomes;
}

absl::Status CheckClean(groundrules::CommandRunner &runner,
                        const std::string &tree) {
  std::vector<std::string> command = {"git", "status", "--porcelain"};
  ASSIGN_OR_RETURN(groundrules::CommandResult status, runner.Run(command));
  if (status.exit_code != 0 || !status.output.empty()) {
    return FailedPreconditionErrorBuilder()
           << tree << " is not a clean checkout: " << status.output;
  }
  return absl::OkStatus();
}

absl::Status CheckBaseline(const Outcomes &outcomes) {
  std::vector<std::string_view> failed;
  for (const auto &[test, outcome] : outcomes) {
    if (outcome != TestOutcome::kPassed) failed.push_back(test);
  }
  if (failed.empty()) return absl::OkStatus();
  return FailedPreconditionErrorBuilder()
         << "did not pass with no mistake planted: "
         << absl::StrJoin(failed, " ");
}

// Runs `tests` with `mistake` in the tree. The file is as it was when this
// returns.
absl::StatusOr<Outcomes> RunWithMistake(
    groundrules::CommandRunner &runner, const PlantOptions &options,
    const PlantedMistake &mistake, const absl::btree_set<std::string> &tests,
    std::string_view flag) {
  std::string path = absl::StrCat(options.tree, "/", mistake.file);
  ASSIGN_OR_RETURN(std::string text, ReadFileToString(path));
  if (mistake.start > mistake.end || mistake.end > text.size()) {
    return OutOfRangeErrorBuilder()
           << mistake.file << " has no bytes " << mistake.start << " to "
           << mistake.end << ": the mistakes are of another commit";
  }
  std::string_view whole = text;
  std::string with_mistake =
      absl::StrCat(whole.substr(0, mistake.start), mistake.replacement,
                   whole.substr(mistake.end));
  absl::StatusOr<Outcomes> outcomes = [&]() -> absl::StatusOr<Outcomes> {
    RETURN_IF_ERROR(WriteStringToFile(path, with_mistake));
    return RunTests(runner, options, tests, flag);
  }();
  RETURN_IF_ERROR(WriteStringToFile(path, text));
  return outcomes;
}

// What the word after a test's label says, with the word after it.
TestOutcome OutcomeOf(std::string_view how, std::string_view next) {
  if (how == "PASSED" || how == "FLAKY,") return TestOutcome::kPassed;
  if (how == "TIMEOUT") return TestOutcome::kFailed;
  // Not `FAILED TO BUILD`.
  if (how == "FAILED" && next != "TO") return TestOutcome::kFailed;
  return TestOutcome::kUnknown;
}

struct OpenPair {
  PairVerdict verdict = {};
  const ReachedCode &test_code;
  const ReachedCode &in_code;

  bool IsOpen() const { return verdict.only_test.empty(); }
  bool Runs(std::string_view line) const {
    return IsOpen() && test_code.contains(line) && in_code.contains(line);
  }
};

absl::StatusOr<std::vector<OpenPair>> OpenPairs(
    const std::vector<TestPair> &pairs, const ReachedByTest &reached) {
  std::vector<OpenPair> open;
  open.reserve(pairs.size());
  for (const TestPair &pair : pairs) {
    auto test = reached.find(pair.test);
    auto in = reached.find(pair.in);
    if (test == reached.end() || in == reached.end()) {
      return NotFoundErrorBuilder()
             << "no coverage of "
             << (test == reached.end() ? pair.test : pair.in);
    }
    open.push_back({.verdict = {.pair = pair},
                    .test_code = test->second,
                    .in_code = in->second});
  }
  return open;
}

// Whether `outcomes` has a test that only the smaller of the pair caught.
bool OnlyTestCaught(const TestPair &pair, const Outcomes &outcomes) {
  return outcomes.at(pair.test) == TestOutcome::kFailed &&
         outcomes.at(pair.in) == TestOutcome::kPassed;
}

// Counts one mistake for `pair`. Not where one of the two did not run.
void Count(const Outcomes &outcomes, PairVerdict &verdict) {
  TestOutcome test = outcomes.at(verdict.pair.test);
  TestOutcome in = outcomes.at(verdict.pair.in);
  if (test == TestOutcome::kUnknown || in == TestOutcome::kUnknown) return;
  if (in == TestOutcome::kPassed) {
    // A failure of `test` that did not come again is a flake, and says nothing.
    if (test == TestOutcome::kPassed) ++verdict.neither;
  } else if (test == TestOutcome::kPassed) {
    ++verdict.only_in;
  } else {
    ++verdict.both;
  }
}

// The tests of the pairs of `open` that `wanted` is true of.
absl::btree_set<std::string> TestsOf(
    const std::vector<OpenPair> &open,
    absl::FunctionRef<bool(const OpenPair &)> wanted) {
  absl::btree_set<std::string> tests;
  for (const OpenPair &pair : open) {
    if (wanted(pair)) {
      tests.insert({pair.verdict.pair.test, pair.verdict.pair.in});
    }
  }
  return tests;
}

// Mixed, so that the first few are of the whole project, and the same at each
// run, so that a run can be repeated.
std::vector<PlantedMistake> Mixed(std::vector<PlantedMistake> mistakes) {
  // The order is meant to be known, and nothing secret comes of it.
  // NOLINTNEXTLINE(bugprone-random-generator-seed,cert-msc32-c,cert-msc51-cpp)
  std::mt19937_64 fixed_order(0);
  absl::c_shuffle(mistakes, fixed_order);
  return mistakes;
}

bool HasFailed(const Outcomes::value_type &outcome) {
  return outcome.second == TestOutcome::kFailed;
}

// Plants `mistake` for the pairs of `open` that it is for and puts what came of
// it in their verdicts. Nothing if it is for none.
absl::StatusOr<std::optional<Outcomes>> TryMistake(
    groundrules::CommandRunner &runner, const PlantOptions &options,
    const PlantedMistake &mistake, std::vector<OpenPair> &open) {
  std::string line = absl::StrCat(mistake.file, ":", mistake.line);
  absl::btree_set<std::string> tests =
      TestsOf(open, [&](const OpenPair &pair) { return pair.Runs(line); });
  if (tests.empty()) return std::nullopt;
  ASSIGN_OR_RETURN(Outcomes outcomes,
                   RunWithMistake(runner, options, mistake, tests, ""));
  absl::btree_set<std::string> again = TestsOf(open, [&](const OpenPair &pair) {
    return pair.Runs(line) && OnlyTestCaught(pair.verdict.pair, outcomes);
  });
  Outcomes repeated;
  if (!again.empty()) {
    ASSIGN_OR_RETURN(repeated, RunWithMistake(runner, options, mistake, again,
                                              "--nocache_test_results"));
  }
  for (OpenPair &pair : open) {
    if (!pair.Runs(line)) continue;
    if (OnlyTestCaught(pair.verdict.pair, outcomes) &&
        OnlyTestCaught(pair.verdict.pair, repeated)) {
      pair.verdict.only_test = mistake.what;
    } else {
      Count(outcomes, pair.verdict);
    }
  }
  return outcomes;
}

}  // namespace

absl::StatusOr<std::vector<PlantedMistake>> ParseMistakes(
    std::string_view json) {
  simdjson::dom::parser parser;
  simdjson::dom::array listed;
  if (parser.parse(json.data(), json.size()).get(listed) != simdjson::SUCCESS) {
    return InvalidArgumentErrorBuilder() << "the mistakes are no JSON array";
  }
  std::vector<PlantedMistake> mistakes;
  for (simdjson::dom::element each : listed) {
    absl::StatusOr<PlantedMistake> mistake = ParseMistake(each);
    if (!mistake.ok()) {
      return InvalidArgumentErrorBuilder()
             << "mistake " << mistakes.size() << ": " << mistake.status();
    }
    mistakes.push_back(*std::move(mistake));
  }
  return mistakes;
}

absl::StatusOr<std::vector<TestPair>> ParsePairs(std::string_view text) {
  std::vector<TestPair> pairs;
  for (std::string_view line : absl::StrSplit(text, '\n')) {
    std::vector<std::string> words =
        absl::StrSplit(line, ' ', absl::SkipEmpty());
    if (words.empty() || absl::StartsWith(line, "#")) continue;
    if (words.size() < 2) {
      return InvalidArgumentErrorBuilder() << "'" << line << "' is no pair";
    }
    pairs.push_back({.test = words[words.size() - 2], .in = words.back()});
  }
  return pairs;
}

Outcomes ParseOutcomes(std::string_view bazel_output) {
  Outcomes outcomes;
  for (std::string_view line : absl::StrSplit(bazel_output, '\n')) {
    if (!absl::StartsWith(line, "//") && !absl::StartsWith(line, "@")) {
      continue;
    }
    std::vector<std::string_view> words =
        absl::StrSplit(line, ' ', absl::SkipEmpty());
    // `LABEL (cached) PASSED in 3s`, `LABEL FAILED in 2 out of 3 in 5s`.
    size_t at = words.size() > 1 && words[1] == "(cached)" ? 2 : 1;
    if (words.size() <= at) continue;
    outcomes[words[0]] =
        OutcomeOf(words[at], words.size() > at + 1 ? words[at + 1] : "");
  }
  return outcomes;
}

absl::StatusOr<std::vector<PairVerdict>> JudgePairs(
    groundrules::CommandRunner &runner, const PlantOptions &options,
    const std::vector<TestPair> &pairs,
    const std::vector<PlantedMistake> &mistakes, const ReachedByTest &reached,
    absl::FunctionRef<void(std::string_view)> on_progress) {
  ASSIGN_OR_RETURN(std::vector<OpenPair> open, OpenPairs(pairs, reached));
  RETURN_IF_ERROR(CheckClean(runner, options.tree));
  ASSIGN_OR_RETURN(
      Outcomes baseline,
      RunTests(runner, options,
               TestsOf(open, [](const OpenPair &) { return true; }), ""));
  RETURN_IF_ERROR(CheckBaseline(baseline));

  int planted = 0;
  for (const PlantedMistake &mistake : Mixed(mistakes)) {
    if (planted == options.limit) break;
    ASSIGN_OR_RETURN(std::optional<Outcomes> outcomes,
                     TryMistake(runner, options, mistake, open));
    if (!outcomes.has_value()) continue;
    ++planted;
    on_progress(absl::StrCat(planted, ". ", mistake.what, ": caught by ",
                             absl::c_count_if(*outcomes, HasFailed), " of ",
                             outcomes->size()));
  }
  std::vector<PairVerdict> verdicts;
  verdicts.reserve(open.size());
  for (OpenPair &pair : open) verdicts.push_back(std::move(pair.verdict));
  return verdicts;
}

}  // namespace bedrock
