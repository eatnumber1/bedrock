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
inline constexpr std::array<std::string_view, 4> kClaims = {
    "KeepsItsGuarantee", "ChangesNoMore", "SetsWhatItChanges", "NeverAnswers"};
// The one that has to be disproved: else the others are proven of nothing.
inline constexpr std::string_view kDisproved = kClaims.back();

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

// A report that each StandInFor in `program`, a library and the stand-ins of
// its guarantees, has one of `proofs`. Below `proven F` are
//   assumes N            how many pairs they leave to prove, if any
//   left: PAIR           for each of these
//   goes into G: LEVEL   for each `of G` line of the claim that F keeps its
//                        guarantee, with how much of G that proves
// It is an error if one of these is not so:
// - Each of `proofs` is of a StandInFor, by the code of the function and of the
//   guarantee and all that they come to.
// - It proves each claim and disproves the one that it has to, by a case that
//   begins where a call does, and takes nothing for granted that no caller
//   would show: no `requires` of a claim, and nothing `trusted`, which might
//   free memory.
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
// `spec` with their lines. It is an error if what ProvenIn asks of `proofs` is
// not so, or if `spec`, which an author wrote, says that a stand-in is proven.
absl::StatusOr<Cut> UseGuarantees(std::string_view program,
                                  std::string_view spec,
                                  std::span<const ProofOfGuarantee> proofs);

}  // namespace bedrock

#endif  // BEDROCK_EQUIVALENCE_GUARANTEES_H_
