// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_GUARANTEE_H_
#define BEDROCK_GUARANTEE_H_

#include <cstddef>

#include "absl/base/nullability.h"

namespace bedrock {

// What a function says of its answer, written once, beside its declaration.
// bedrock/proof/guaranteed.h makes of it what the proof of the function checks,
// and the stand-in for the function in the proofs of its callers. It is no
// contract of C++26, which may be checked when the program runs: this is always
// proven, and never checked then.
//   template <>
//   struct Guarantee<&F> {
//     // Whether F(arguments...) may give `answer`.
//     static bool Allows(ARGUMENTS..., const ANSWER &answer);
//   };
//
// Three more members are for functions that do more. Only bedrock/equivalence
// proves a guarantee that has one of them, and crux none:
//     // What each caller has to keep to, and is proven to: also that there is
//     // memory where an argument points to (bedrock_has_object, in
//     // bedrock/equivalence/object.h), and that it is set (bedrock_is_set).
//     static bool Requires(ARGUMENTS...);
//     // All that F may change: everything else is as it was. It may read the
//     // memory. Without it F changes nothing. What F may leave unset of it is
//     // as set as before, unless `Allows` says that it is set.
//     static std::array<Bytes, N> Changes(ARGUMENTS...);
//     // What `Allows` has to know of what was there before: it is given this
//     // as its last argument, and finds the memory as F leaves it.
//     static BEFORE Before(ARGUMENTS...);
// All three are asked before F runs, in this order, by the proof of F and by
// the stand-in alike.

// F is one that the library with the header defines: of another's, such as
// Abseil's, a proof by crux may be of a stub. One by bedrock/equivalence is of
// the code that the caller has: //bedrock/abseil_proof has those. The guarantee
// is of the answer to the arguments alone, so F does nothing else.
// LIBRARY_guarantees_list_test refuses an F that uses a variable, and
// guaranteed.h one that is given a reference to change (guarantees_here() in
// guarantees.bzl). Nothing checks the rest, and a caller's proof relies on it:
// - Without `Changes`, F changes nothing through a pointer in an argument.
// - The variables of Abseil and of the C and C++ libraries do no harm.
// - The proof is of errors without a text, and a caller may give one with it.
template <auto function>
struct Guarantee;

// `size` bytes from `first` on.
struct Bytes {
  void *absl_nonnull first;
  size_t size;
};

}  // namespace bedrock

#endif  // BEDROCK_GUARANTEE_H_
