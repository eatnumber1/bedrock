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
// arguments alone, so F does nothing else. Nothing checks any of this, and a
// caller's proof relies on it:
// - What F changes besides, a global or what an argument points to, the
//   stand-in leaves as it is.
// - A global that F reads has its first value in the proof.
// - The proof is of the arguments that AnyOf gives (promised.h), and a caller
//   may give another.
template <auto function>
struct Promise;

}  // namespace bedrock

#endif  // BEDROCK_PROMISE_H_
