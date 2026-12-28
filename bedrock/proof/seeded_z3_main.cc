// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// Z3 with another random seed than its own (0), for the second try of a run of
// crux-llvm (crux_run.h), which starts a program named z3 and has no option for
// its seed. It is that program: it becomes the Z3 that $CRUX_RUN_Z3 names, with
// the seed before the arguments it was given.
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
  std::string &z3 = variables["CRUX_RUN_Z3"];
  // The first names it by its path: that of @z3_prebuilt finds its files so
  // (third_party/llvm/launcher_main.cc).
  // chosen: any other than 0, the default of smt.random_seed (Z3 4.15.2,
  // `z3 -pm:smt`).
  std::vector<std::string> argv = {z3, "smt.random_seed=1"};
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
