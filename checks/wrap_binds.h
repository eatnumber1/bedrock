// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Whether each `-Wl,--wrap=X` of a program binds something. The linker ignores
// a --wrap of a symbol that nobody references, so where X is misspelt or its
// function has another name since, the program links and the real function
// runs.
//
// A program that counts (bedrock/testonly/wrapper_calls.h) has a counter for
// each X, so that a wrapper that never fires fails its test, and a symbol by
// which its target declares what that covers.
#ifndef GROUNDRULES_CHECKS_WRAP_BINDS_H_
#define GROUNDRULES_CHECKS_WRAP_BINDS_H_

#include <string>
#include <string_view>
#include <vector>

#include "absl/container/flat_hash_set.h"
#include "groundrules/refusal.h"

namespace groundrules {

// A program that links with wraps.
struct WrapTarget {
  std::string label;
  // The linkopts that say "wrap".
  std::vector<std::string> linkopts;
  // Whether each wrapper has to say when it fires.
  bool counts = true;
  // The macro of the BUILD file that made the program (generator_function).
  std::string generator;
};

// The X of each `-Wl,--wrap=X` (or `-Wl,--wrap,X`, `-Wl,-wrap=X`,
// `-Wl,-wrap,X`) of `target`, in order. A linkopt that says "wrap" in another
// form, or has more than one name, is added to `problems`: the check could not
// see that wrap.
std::vector<std::string> WrappedNames(const WrapTarget &target,
                                      std::vector<Refusal> &problems);

// The symbols of a program, from what `llvm-nm -P` prints.
struct NmSymbols {
  absl::flat_hash_set<std::string> defined;
  absl::flat_hash_set<std::string> undefined;
};
NmSymbols ReadNmSymbols(std::string_view posix_nm);

// What is wrong with `target`, whose symbols are `symbols`: a missing __wrap_X
// or X, a counter or a declaration that is missing, and a __wrap_Y that no
// --wrap=Y asks for, so that Y runs.
std::vector<Refusal> CheckWrapBinary(const WrapTarget &target,
                                     const NmSymbols &symbols);

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_WRAP_BINDS_H_
