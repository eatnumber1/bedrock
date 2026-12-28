// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// Which lines of the source a proof runs (crux.bzl, reached_lines): what a
// coverage report says of a test. The first instruction of each line in each
// block of the bitcode sets a flag of the line. Where the proof's entry returns
// stands, for each flag that is set, a check of a new symbolic value, which
// crux-llvm disproves if an input that the proof allows ran the line. An input
// that an assumption excludes only after the line does not count, nor does one
// that never returns. Such a run proves nothing.
#ifndef BEDROCK_PROOF_REACHED_LINES_H_
#define BEDROCK_PROOF_REACHED_LINES_H_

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
// check for each line of a file whose path begins with `files`; `entry` is the
// function that the proof runs. A line is run
// where it was inlined, too. The proof's own checks are taken out: another run
// proves them, and this one would only take its time over them.
//
// An instruction that names no place, which the optimizer made of several, has
// no check, nor has a line of which it left nothing: it is then not said that
// the proof runs it. An error if the module names no line at all, or `entry`
// does not return.
absl::StatusOr<ProbedModule> ProbeLines(std::string_view module,
                                        std::string_view files,
                                        std::string_view entry);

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
