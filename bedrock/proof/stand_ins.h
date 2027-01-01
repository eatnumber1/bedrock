// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_PROOF_STAND_INS_H_
#define BEDROCK_PROOF_STAND_INS_H_

#include <string>
#include <string_view>

#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/status/statusor.h"

namespace bedrock {

// Which stand-ins a module may have and not use. One file has those of all
// calls of the C library, for many proofs.
enum class MayBeUnused { kNone, kThoseOfTheCLibrary, kAny };

// The text of `module` (llvm-dis) in which each function that has a StandInFor
// (guaranteed.h) is that stand-in, wherever `module` uses it. An error if one
// is used nowhere that `may_be_unused` does not allow: a proof that names it
// would say that it rests on what it does not. A call that clang had put in
// line has the real body, and stays so without a word.
absl::StatusOr<std::string> UseStandIns(std::string_view module,
                                        MayBeUnused may_be_unused);

// The symbols of the functions that `module` has a StandInFor of, each with
// that of its stand-in.
absl::StatusOr<absl::btree_map<std::string, std::string>> StandInsIn(
    std::string_view module);

// The symbols of the functions that `module` (llvm-dis) has a StandInFor of.
absl::StatusOr<absl::btree_set<std::string>> FunctionsWithStandIn(
    std::string_view module);

}  // namespace bedrock

#endif  // BEDROCK_PROOF_STAND_INS_H_
