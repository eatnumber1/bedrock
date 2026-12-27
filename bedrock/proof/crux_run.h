// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_PROOF_CRUX_RUN_H_
#define BEDROCK_PROOF_CRUX_RUN_H_

#include <optional>
#include <string>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/time/time.h"

namespace bedrock {

// One run of crux-llvm (crux.bzl, crux_run).
struct CruxRun {
  // The program and its arguments: argv[0] is its path.
  std::vector<std::string> argv;
  // After this the run is killed. crux-llvm's own clocks are off, so that no
  // verdict depends on one: a run ends by its verdict, or is red by this.
  absl::Duration limit = absl::ZeroDuration();
  // The absolute paths of programs that crux-llvm looks for: their directories
  // come before the caller's PATH.
  std::vector<std::string> programs;
  // Where crux-llvm builds (its BLDDIR). Made if it is not there.
  std::string scratch;
  // Of a run that prints its whole memory: what the verdict is to name, and
  // only the lines that it reads are in the text (verdict.h, KeepScanned).
  std::optional<std::string> keep = std::nullopt;
};

struct CruxOutput {
  // What the program wrote, to both its outputs, then "exit N".
  std::string text;
  // How much memory and time the run took, for a person to read: it differs
  // from run to run, so no verdict may read it.
  std::string measure;
  // As a shell gives it: 128 and more is the signal that ended the run, or its
  // limit (137).
  int status = 0;
};

absl::StatusOr<CruxOutput> RunCrux(const CruxRun &run);

}  // namespace bedrock

#endif  // BEDROCK_PROOF_CRUX_RUN_H_
