// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_PROOF_BY_VALUE_H_
#define BEDROCK_PROOF_BY_VALUE_H_

#include <string>
#include <string_view>

#include "absl/status/statusor.h"

namespace bedrock {

// The text of an LLVM module (llvm-dis) in which each function copies the
// structs that it is given by value in memory (`byval`), and uses the copies.
//
// The machine makes such a copy at the call. crux-llvm 0.12 makes none: it
// hands on the caller's own struct, so a function that changed its argument
// would change what the caller has, and a proof could pass, or fail, on that.
//
// An error for a type whose size is not known here (x86-64's are).
absl::StatusOr<std::string> CopyByValueArguments(std::string_view module);

}  // namespace bedrock

#endif  // BEDROCK_PROOF_BY_VALUE_H_
