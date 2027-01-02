// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// Runs a proof as a test, with one planted mistake (planted_proof.h) on: the
// one that TEST_RUN_NUMBER and --planted_numbers say. Of a mistake that the
// proof has nothing of, it says that the proof holds, without a run. With
// --planted_list it only says which mistakes the proof has.
// It writes what a googletest program writes of a case, which
// //tools/redundant_tests reads.
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/container/btree_set.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_join.h"
#include "absl/strings/strip.h"
#include "bedrock/environment.h"
#include "bedrock/proof/crux_module.h"
#include "bedrock/proof/crux_run.h"
#include "bedrock/proof/planted_proof.h"
#include "bedrock/proof/verdict.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"

namespace {

// The name, the mode, two programs and the module (Holds).
constexpr size_t kOwnArguments = 5;

// Takes `--planted_numbers=`, `--planted_list=` and each `--end=` out of
// `args`.
struct Planted {
  std::optional<std::string> numbers;
  bool list = false;
  std::vector<std::string_view> ends;
  std::vector<std::string> rest;
};

absl::StatusOr<Planted> PlantedOf(std::span<const std::string> args) {
  Planted planted;
  for (const std::string &argument : args) {
    std::string_view word = argument;
    if (absl::ConsumePrefix(&word, "--planted_numbers=")) {
      if (planted.numbers.has_value()) {
        return bedrock::InvalidArgumentErrorBuilder()
               << "two --planted_numbers=";
      }
      planted.numbers = std::string(word);
      continue;
    }
    if (absl::ConsumePrefix(&word, "--planted_list=")) {
      planted.list = true;
      continue;
    }
    if (absl::ConsumePrefix(&word, "--end=")) {
      planted.ends.push_back(word);
      continue;
    }
    planted.rest.push_back(argument);
  }
  return planted;
}

// `args` are the name of the proof, the mode of its verdict (verdict.h), the
// paths of llvm-dis, of llvm-as and of the module that crux-llvm reads; then
// those of crux_run_main.cc, whose last is that module. An `--end=` names an
// end that the proof has to come to (verdict.h).
absl::StatusOr<bool> Holds(std::span<const std::string> args) {
  ASSIGN_OR_RETURN(Planted planted, PlantedOf(args));
  if (planted.rest.size() < kOwnArguments) {
    return bedrock::InvalidArgumentErrorBuilder() << "too few arguments";
  }
  auto environment = bedrock::ReadEnvironment();
  std::optional<std::string_view> run_number;
  if (auto run = environment.find("TEST_RUN_NUMBER");
      run != environment.end()) {
    run_number = run->second;
  }
  std::optional<std::string_view> numbers;
  if (planted.numbers.has_value()) numbers = *planted.numbers;
  ASSIGN_OR_RETURN(int number, bedrock::MistakeOfRun(run_number, numbers));
  auto tmp = environment.find("TEST_TMPDIR");
  if (tmp == environment.end()) {
    return bedrock::InvalidArgumentErrorBuilder() << "TEST_TMPDIR is not set";
  }
  std::string module = absl::StrCat(tmp->second, "/planted.bc");
  ASSIGN_OR_RETURN(std::string text,
                   bedrock::TurnMistakeOn({.dis = planted.rest[2],
                                           .as = planted.rest[3],
                                           .input = planted.rest[4],
                                           .output = module},
                                          number));
  absl::btree_set<int> mistakes = bedrock::MistakesIn(text);
  if (planted.list) {
    absl::PrintF("Proof.%s has the mistakes: %s\n", planted.rest[0],
                 absl::StrJoin(mistakes, " "));
    return true;
  }
  if (number != 0 && !mistakes.contains(number)) return true;

  std::vector<std::string> crux(planted.rest.begin() + kOwnArguments,
                                planted.rest.end());
  crux.back() = module;
  ASSIGN_OR_RETURN(bedrock::CruxRun run, bedrock::CruxRunOf(crux));
  run.scratch = absl::StrCat(module, ".build");
  ASSIGN_OR_RETURN(bedrock::CruxOutput made, bedrock::RunCrux(run));
  bedrock::Verdict verdict =
      bedrock::JudgeEnds(planted.rest[1], made.text, planted.ends);
  absl::PrintF("%s\n", verdict.report);
  return verdict.green;
}

}  // namespace

int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> given =
      bedrock::SpanOf(argv, static_cast<size_t>(argc)).subspan(1);
  std::vector<std::string> args(given.begin(), given.end());
  std::string name = args.empty() ? "" : args.front();
  absl::PrintF("[ RUN      ] Proof.%s\n", name);
  absl::StatusOr<bool> holds = Holds(args);
  if (!holds.ok()) {
    absl::PrintF("%s\n", holds.status().ToString());
    return 2;
  }
  absl::PrintF("[%s] Proof.%s (0 ms)\n", *holds ? "       OK " : "  FAILED  ",
               name);
  return *holds ? 0 : 1;
}
