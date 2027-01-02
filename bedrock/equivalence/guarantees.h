// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The proof of a caller over the stand-ins of what it calls, each made of a
// guarantee (bedrock/guarantee.h) that has a proof of its own.
#ifndef BEDROCK_EQUIVALENCE_GUARANTEES_H_
#define BEDROCK_EQUIVALENCE_GUARANTEES_H_

#include <array>
#include <span>
#include <string>
#include <string_view>

#include "absl/status/statusor.h"
#include "bedrock/equivalence/cut.h"

namespace bedrock {

// The claims of a ClaimsOf (bedrock/proof/guaranteed.h), in its order.
inline constexpr std::array<std::string_view, 3> kClaims = {
    "KeepsItsGuarantee", "ChangesNoMore", "SetsWhatItChanges"};

// `program`, of the one ClaimsOf that it has, with its claims named so.
absl::StatusOr<std::string> NameClaims(std::string_view program);

// What a guarantee_proof was given, and what it says.
struct ProofOfGuarantee {
  struct Claim {
    std::string spec;
    std::string report;
  };
  std::string program;                            // from NameClaims
  std::array<Claim, kClaims.size()> claims = {};  // in the order of kClaims
};

// A report of whether each function that has a StandInFor in `program` has one
// of `proofs`, which proves each claim of it. It is an error if one has none,
// or if one of `proofs` is of no function there. Below `proven F` are
//   assumes N            how many pairs the reports of its claims have, if any
//   goes into G: LEVEL   for each `of G` line of the claim that F keeps its
//                        guarantee, with how much of G that proves
absl::StatusOr<std::string> ProvenIn(std::string_view program,
                                     std::span<const ProofOfGuarantee> proofs);

// The same of what crux proved of a library: `list` is its GuaranteeList
// (bedrock/proof/guarantee_list.h), `output` what crux wrote, and `replaced`
// what stubs are there in place of, a symbol a line. Each of those is assumed,
// and each variable of `list`, whose first value the proof takes. crux does not
// say which bodies it went into. It is an error if `output` is of no proof.
absl::StatusOr<std::string> ProvenByCrux(std::string_view list,
                                         std::string_view output,
                                         std::string_view replaced);

// `program` with each stand-in of a StandInFor in place of its function, and
// `spec` with their lines. It is an error if one of these is not so:
// - Each function has one of `proofs`, and each of these is of one.
// - That is a proof of the same function and of the same guarantee, by their
//   code and all that it comes to. So a proof of another version is none.
// - It proves each claim, and its specification takes nothing for granted that
//   no caller would show: no `requires` of a claim, and nothing `trusted`,
//   which might free memory. Nor has its report a pair of such a thing. One of
//   what is left to prove in the function itself stays in its own file.
// - `spec`, which an author wrote, doesn't say that a stand-in is proven.
absl::StatusOr<Cut> UseGuarantees(std::string_view program,
                                  std::string_view spec,
                                  std::span<const ProofOfGuarantee> proofs);

}  // namespace bedrock

#endif  // BEDROCK_EQUIVALENCE_GUARANTEES_H_
