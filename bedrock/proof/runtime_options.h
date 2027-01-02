// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_PROOF_RUNTIME_OPTIONS_H_
#define BEDROCK_PROOF_RUNTIME_OPTIONS_H_

#include <string>
#include <string_view>

#include "absl/status/statusor.h"

namespace bedrock {

// A copy of `program`, a release of crux-llvm, whose runtime takes every option
// of its command line (crux.bzl, heap_limit).
//
// GHC's runtime bounds the heap of a program with -M, and the release refuses
// that option: it was linked without -rtsopts. Which options the runtime takes
// is a number that `main` writes into the RtsConfig that it hands to the
// runtime (GHC 9.10, rts/include/RtsAPI.h): 3, those that are safe for
// everybody, and here 4, all. Nothing else of the program differs, so what it
// proves is what the release proves. A release linked with -rtsopts ends this:
// runtime_options_test is then red, and this goes.
//
// The program has no symbols, so what is looked for is the code of `main` that
// fills in the struct: that number and the three fields after it. An error
// unless it is there once.
absl::StatusOr<std::string> WithEveryRuntimeOption(std::string program);

}  // namespace bedrock

#endif  // BEDROCK_PROOF_RUNTIME_OPTIONS_H_
