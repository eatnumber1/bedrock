// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// The module crux-llvm 0.12 reads, from the bitcode clang writes (crux.bzl,
// crux_module).
#ifndef BEDROCK_PROOF_CRUX_MODULE_H_
#define BEDROCK_PROOF_CRUX_MODULE_H_

#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"

namespace bedrock {

// What a proof changes in the module's text besides: in each line, the first
// match of `pattern`, for `replacement`, where \1 is the pattern's first group
// (RE2::Replace).
struct Rewrite {
  std::string pattern;
  std::string replacement;
};

// "PATTERN=>REPLACEMENT", as an argument of the program gives it. An error if
// RE2 takes them for none.
absl::StatusOr<Rewrite> ParseRewrite(std::string_view argument);

// The text of `module` (llvm-dis) with `rewrites`, each in turn, and then with
// what crux-llvm does not read written in a way that it does. crux_module.cc
// says what, for each. A form that nothing here matches stays as it is, and
// crux-llvm refuses the module.
std::string RewriteForCrux(std::string_view module,
                           std::span<const Rewrite> rewrites);

// The text of `module` with what LLVM 23 writes as LLVM 22 wrote it.
std::string RewriteFromLlvm23(std::string_view module);

// The text of `module` with the same number for each line and column of the
// source in it, no place of an assembler, and one name for all settings of the
// build in a path, so that code that only moved gives the same module and its
// proofs do not run again. A proof is then of a program whose log and errors
// name other lines; no code may decide anything by one.
std::string ForgetLines(std::string_view module);

// The text of `module` without the types that tell the optimizer which accesses
// cannot meet (TBAA), which crux-llvm does not read. The name of a type in a
// function has a number that counts the types before it, so other code changed
// it. Without them a module says less, so nothing more can be proved of it.
std::string ForgetAccessTypes(std::string_view module);

// What the program argv[0], one of LLVM's, writes to its standard output. An
// error if it fails.
absl::StatusOr<std::string> OutputOf(const std::vector<std::string> &argv);

struct CruxModule {
  // The paths of LLVM's programs. `extract` is empty for bitcode that has only
  // what is needed.
  std::string dis;
  std::string as;
  std::string extract = {};
  // The path of llvm-link, and of bitcode of which what `input` needs is
  // linked with it; or both empty.
  std::string link = {};
  std::string library = {};
  // Whether nothing is done but what LLVM 23 needs, the copies of what is given
  // by value (by_value.h), ForgetLines, ForgetAccessTypes and
  // NumberNamesInOrder (stable_names.h).
  bool ready = false;
  // Whether a stand-in may be of a function that nothing uses (stand_ins.h).
  bool unused_stand_ins = false;
  std::span<const Rewrite> rewrites = {};
  std::string input;
  // The module is written here. Files beside it, with this name and more, are
  // the steps before.
  std::string output;
};

absl::Status MakeCruxModule(const CruxModule &module);

// Writes `module.input`, which MakeCruxModule made, to `module.output` with
// that one planted mistake on (planted_proof.h). Returns its text.
absl::StatusOr<std::string> TurnMistakeOn(const CruxModule &module, int number);

}  // namespace bedrock

#endif  // BEDROCK_PROOF_CRUX_MODULE_H_
