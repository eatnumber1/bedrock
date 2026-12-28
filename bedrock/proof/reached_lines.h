// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// Which lines of the source a proof runs (crux.bzl, reached_lines): what a
// coverage report says of a test. The first instruction of each line in each
// block of the bitcode sets a flag of the line. Where the proof's entry, or
// another end of its runs, returns stands, for each flag that is set, a check
// of a new symbolic value, which crux-llvm disproves if an input that the proof
// allows ran the line. An input that an assumption excludes after the line, but
// before the end, does not count, nor does one that meets no end.
#ifndef BEDROCK_PROOF_REACHED_LINES_H_
#define BEDROCK_PROOF_REACHED_LINES_H_

#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/statusor.h"

namespace bedrock {

struct ProbedModule {
  // The module's text, without the lines' numbers: code that only moved gives
  // the same, and crux-llvm does not run again.
  std::string text;
  // FILE:LINE of each check, whose number is the place in this list.
  std::vector<std::string> lines;
};

// The text of `module` (llvm-dis; compiled with -gline-tables-only) with such a
// check for each line of a file whose path begins with `files`, also where it
// was inlined, and without the proof's own checks, which another run proves.
// The checks stand where one of `ends` returns: the function that the proof
// runs, and what it calls in the place of one that does not come back
// (_exit(2)).
//
// An instruction that names no place, or a line without one, has no check: it
// is not said that the proof runs it. An error if the module names no line at
// all, or one of `ends` does not return.
absl::StatusOr<ProbedModule> ProbeLines(std::string_view module,
                                        std::string_view files,
                                        std::span<const std::string> ends);

// A report of the run of such a module: a line `reached FILE:LINE` or `missed
// FILE:LINE` for each of `lines`, sorted, from crux-llvm's output (`exit N` at
// its end). A check that the solver could not decide is no line reached. An
// error if the run did not end by itself.
absl::StatusOr<std::string> ReachedLines(std::string_view crux_output,
                                         const std::vector<std::string> &lines);

// The lines that one of `reports`, each of a proof, says are reached: `reached
// FILE:LINE`, each once, sorted as text.
std::string ReachedByAny(const std::vector<std::string> &reports);

}  // namespace bedrock

#endif  // BEDROCK_PROOF_REACHED_LINES_H_
