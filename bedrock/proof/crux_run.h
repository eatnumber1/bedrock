// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_PROOF_CRUX_RUN_H_
#define BEDROCK_PROOF_CRUX_RUN_H_

#include <optional>
#include <span>
#include <string>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "bedrock/proof/named_arguments.h"

namespace bedrock {

// A second try of a run, with another random seed for Z3.
//
// By chance, Z3 can search for hours for the answer to a question that it
// answers in seconds with another seed. No event tells such a search from a
// slow one, so a clock starts the second try. It decides only what the run
// costs: the first try goes on beside the second, each is a whole run whose
// verdict holds whatever the seed is, and the limit is that of both.
struct SecondTry {
  // How long the first try has to itself.
  absl::Duration after = absl::ZeroDuration();
  // The path of the program that crux-llvm starts as Z3 in this try
  // (seeded_z3_main.cc), by a link named z3.
  std::string seeded_z3;
  // The path of Z3 itself, which the seeded one starts.
  std::string z3;
};

// One run of crux-llvm (crux.bzl, crux_run).
struct CruxRun {
  // The program and its arguments: argv[0] is its path.
  std::vector<std::string> argv;
  // After this the run is killed. crux-llvm's own clocks are off, so that no
  // verdict depends on one: a run ends by its verdict, or is red by this.
  absl::Duration limit = absl::ZeroDuration();
  // The paths of programs that crux-llvm looks for: their directories come
  // before the caller's PATH.
  std::vector<std::string> programs;
  // Where crux-llvm builds (its BLDDIR). Made if it is not there.
  std::string scratch;
  // Of a run that prints its whole memory: what the verdict is to name, and
  // only the lines that it reads are in the text (verdict.h, KeepScanned).
  std::optional<std::string> keep = std::nullopt;
  // The first try that ends by itself with a verdict, proved or disproved, is
  // the run's output; the other is then killed. Without one that does, the
  // output is the first try's.
  std::optional<SecondTry> second = std::nullopt;
};

struct CruxOutput {
  // What the program wrote, to both its outputs, then "exit N".
  std::string text;
  // How much memory (of its largest process) and time the run took, and which
  // try the text is of, for a person to read: it differs from run to run, so no
  // verdict may read it.
  std::string measure;
  // As a shell gives it: 128 and more is the signal that ended the run, or its
  // limit (137).
  int status = 0;
};

// The arguments of crux_run_main.cc, which says what they are.
absl::StatusOr<NamedArguments> ParseCruxArguments(
    std::span<const std::string> args);
absl::StatusOr<CruxRun> CruxRunOf(std::span<const std::string> args);

// Not for two threads at once: with a second try it uses SIGUSR1.
absl::StatusOr<CruxOutput> RunCrux(const CruxRun &run);

}  // namespace bedrock

#endif  // BEDROCK_PROOF_CRUX_RUN_H_
