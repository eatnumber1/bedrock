// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// Z3 with an option that crux-llvm has none for, in a run of it (crux_run.h).
// crux-llvm starts a program named z3. This is that program: it becomes the Z3
// that $CRUX_RUN_Z3 names, with $CRUX_RUN_Z3_OPTION before the arguments it was
// given.
//
// The proofs run this from @proof_runner, bedrock at a fixed commit: for a
// change here to reach them, move that pin (MODULE.bazel).
#include <cstddef>
#include <span>
#include <string>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/container/flat_hash_map.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/strings/str_format.h"
#include "bedrock/environment.h"
#include "bedrock/span_of.h"
#include "bedrock/syscalls_process.h"

namespace {

// Returns only on failure.
absl::Status Become(std::span<const std::string> arguments) {
  using Variables = absl::flat_hash_map<std::string, std::string>;
  ASSIGN_OR_RETURN(Variables variables, bedrock::ReadEnvironment());
  std::string z3 = variables["CRUX_RUN_Z3"];
  // The first names it by its path: that of @z3_prebuilt finds its files so
  // (third_party/llvm/launcher_main.cc).
  std::vector<std::string> argv = {z3, variables["CRUX_RUN_Z3_OPTION"]};
  argv.insert(argv.end(), arguments.begin(), arguments.end());
  return bedrock::syscalls::execv(z3, argv);
}

}  // namespace

int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> args =
      bedrock::SpanOf(argv, static_cast<size_t>(argc)).subspan(1);
  absl::Status failed =
      Become(std::vector<std::string>(args.begin(), args.end()));
  absl::FPrintF(stderr, "$CRUX_RUN_Z3: %s\n", failed.ToString());
  return 1;
}
