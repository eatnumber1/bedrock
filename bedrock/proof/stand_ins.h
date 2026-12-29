// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_PROOF_STAND_INS_H_
#define BEDROCK_PROOF_STAND_INS_H_

#include <string>
#include <string_view>

#include "absl/status/statusor.h"

namespace bedrock {

// The text of `module` (llvm-dis) in which each function that has a StandInFor
// (promised.h) is that stand-in, wherever `module` uses it. An error if one is
// used nowhere, unless `may_be_unused`: a proof that names it would say that it
// rests on what it does not. A call that clang had put in line has the real
// body, and stays so without a word.
absl::StatusOr<std::string> UseStandIns(std::string_view module,
                                        bool may_be_unused);

}  // namespace bedrock

#endif  // BEDROCK_PROOF_STAND_INS_H_
