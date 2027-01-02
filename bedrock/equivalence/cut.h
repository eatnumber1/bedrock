// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What a proof of one claim comes to, of a program and its specification. A
// change elsewhere in the program leaves both byte for byte as they were, so
// the proof is not run again. The proof of a cut (`--cut` of
// equivalence_main) has the verdict of the proof of the whole, and its
// `assumed` lines but those of trusted functions that the claim never comes to.
#ifndef BEDROCK_EQUIVALENCE_CUT_H_
#define BEDROCK_EQUIVALENCE_CUT_H_

#include <optional>
#include <string>
#include <string_view>

#include "absl/status/statusor.h"
#include "bedrock/equivalence/spec.h"

namespace bedrock {

struct Cut {
  std::string program;
  std::string spec;
};

// `program` is the text that llvm-dis writes. Without a `claim` it is cut to
// what all `true` lines come to. A name that is needed and not there is an
// error, and so is a `trusted` line that no claim comes to, which the proof of
// a cut can't tell.
absl::StatusOr<Cut> CutOf(std::string_view program, std::string_view spec,
                          std::optional<std::string_view> claim,
                          SpecWriter writer = SpecWriter::kAuthor);

}  // namespace bedrock

#endif  // BEDROCK_EQUIVALENCE_CUT_H_
