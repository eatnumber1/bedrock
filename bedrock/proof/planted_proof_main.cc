// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// Runs a proof as a test, with one planted mistake (planted_proof.h) on: the
// one that TEST_RUN_NUMBER and PLANTED_NUMBERS say. Of a mistake that the
// proof has nothing of, it says that the proof holds, without a run. With
// PLANTED_LIST it only says which mistakes the proof has.
// It writes what a googletest program writes of a case, which
// //tools/own_mistakes reads.
#include <cstddef>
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

// `args` are the name of the proof, the mode of its verdict (verdict.h), the
// paths of llvm-dis, of llvm-as and of the module that crux-llvm reads; then
// those of crux_run_main.cc, whose last is that module.
absl::StatusOr<bool> Holds(std::span<const std::string> args) {
  if (args.size() < kOwnArguments) {
    return bedrock::InvalidArgumentErrorBuilder() << "too few arguments";
  }
  ASSIGN_OR_RETURN(auto environment, bedrock::ReadEnvironment());
  ASSIGN_OR_RETURN(int number, bedrock::MistakeOfRun(environment));
  std::string module = absl::StrCat(environment["TEST_TMPDIR"], "/planted.bc");
  ASSIGN_OR_RETURN(
      std::string text,
      bedrock::TurnMistakeOn(
          {.dis = args[2], .as = args[3], .input = args[4], .output = module},
          number));
  absl::btree_set<int> mistakes = bedrock::MistakesIn(text);
  if (environment.contains("PLANTED_LIST")) {
    absl::PrintF("Proof.%s has the mistakes: %s\n", args[0],
                 absl::StrJoin(mistakes, " "));
    return true;
  }
  if (number != 0 && !mistakes.contains(number)) return true;

  std::vector<std::string> crux(args.begin() + kOwnArguments, args.end());
  crux.back() = module;
  ASSIGN_OR_RETURN(bedrock::CruxRun run, bedrock::CruxRunOf(crux));
  run.scratch = absl::StrCat(module, ".build");
  ASSIGN_OR_RETURN(bedrock::CruxOutput made, bedrock::RunCrux(run));
  bedrock::Verdict verdict = bedrock::Judge(args[1], made.text, "");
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
