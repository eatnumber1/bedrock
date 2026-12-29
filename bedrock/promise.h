// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_PROMISE_H_
#define BEDROCK_PROMISE_H_

namespace bedrock {

// What a function promises of its answer, written once, beside its declaration.
// bedrock/proof/promised.h makes of it what the proof of the function checks,
// and the stand-in for the function in the proofs of its callers.
//   template <>
//   struct Promise<&F> {
//     // Whether F(arguments...) may give `answer`.
//     static bool Allows(ARGUMENTS..., const ANSWER &answer);
//   };

// F is one that the library with the header defines: of another's, such as
// Abseil's, the proof may be of a stub. The promise is of the answer to the
// arguments alone, so F does nothing else. LIBRARY_promises_list_test refuses an
// F that uses a variable, and promised.h one that is given a reference to change
// (promises_here() in promises.bzl). Nothing checks the rest, and a caller's
// proof relies on it:
// - What F changes through a pointer in an argument, the stand-in leaves.
// - The variables of Abseil and of the C and C++ libraries do no harm.
// - The proof is of errors without a text, and a caller may give one with it.
template <auto function>
struct Promise;

}  // namespace bedrock

#endif  // BEDROCK_PROMISE_H_
