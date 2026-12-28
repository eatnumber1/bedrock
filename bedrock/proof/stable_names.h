// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// clang and llvm-link give a number to a name that is taken: a second `.str`
// is `.str.1`, and a third module's is `.str.1.7`. The numbers count what is in
// the whole program, so code that a proof does not reach changes them in its
// module, and the proof would run again.
#ifndef DCFS_BEDROCK_PROOF_STABLE_NAMES_H_
#define DCFS_BEDROCK_PROOF_STABLE_NAMES_H_

#include <string>
#include <string_view>

namespace bedrock {

// The text of `module` (llvm-dis) in which the numbers at the end of the names
// of globals and of types count from 1, for each name without them, in the
// order in which the text has them. Two names stay two names.
std::string NumberNamesInOrder(std::string_view module);

}  // namespace bedrock

#endif  // DCFS_BEDROCK_PROOF_STABLE_NAMES_H_
