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
//     // What each caller has to keep to, and is proven to. That a whole object
//     // is where a reference leads to goes without saying.
//     static bool Requires(ARGUMENTS...);
//     // All that F may change: everything else is as it was. It may read the
//     // memory. Without it F changes nothing.
//     static std::array<Bytes, N> Changes(ARGUMENTS...);
//     // What `Allows` has to know of what was there before: it is given this
//     // as its last argument, and finds the memory as F leaves it.
//     static BEFORE Before(ARGUMENTS...);
// All three are asked before F runs, in this order, by the proof of F and by
// the stand-in alike.

// Three are for a call of the C library, which has no proof:
//     // What it reads, which its caller has set.
//     static std::span<const char> Reads(ARGUMENTS...);
//     // What it may change beside `Changes`.
//     static std::span<char> Fills(ARGUMENTS...);
//     // Either may be a range of such spans, which are as one after another.
//     // How many of the first of these are set after `answer`. Nobody knows
//     // whether it changed the others. It is asked before `Allows`, and so of
//     // answers that F does not give.
//     static size_t Filled(ARGUMENTS..., ANSWER answer);

// F may be a member, `Guarantee<&C::F>`. Each of these then has the object as
// its first argument, `const C &self`, or `C &self` in `Changes`. To name a
// private field it is a friend: `template <auto> friend struct Guarantee;`.
// That F is const is no proof that it changes nothing, so crux proves none of
// one. Nor of one that answers nothing: its `Allows` has no answer.

// F is one that the library with the header defines: of another's, such as
// Abseil's, the proof may be of a stub. The guarantee is of the answer to the
// arguments alone, so F does nothing else. LIBRARY_guarantees_list_test refuses
// an F that uses a variable, and guaranteed.h one that is given a reference to
// change (guarantees_here() in guarantees.bzl). Nothing checks the rest, and a
// caller's proof relies on it:
// - Without `Changes`, F changes nothing through a pointer in an argument.
// - The variables of Abseil and of the C and C++ libraries do no harm.
// - The proof is of errors without a text, and a caller may give one with it.
template <auto function>
struct Guarantee;

// Whether each value of its bytes is a T, so that a stand-in can answer with
// any (AnyOf in bedrock/proof/guaranteed.h). Not if it has a pointer, a bool or
// an enum without a type of its own. No trait says that, so each T is named.
template <typename T>
inline constexpr bool kIsOfAnyBytes = false;

// `size` bytes from `first` on.
struct Bytes {
  void *absl_nonnull first;
  size_t size;
};

}  // namespace bedrock

#endif  // BEDROCK_GUARANTEE_H_
