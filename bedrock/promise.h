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
template <auto function>
struct Promise;

}  // namespace bedrock

#endif  // BEDROCK_PROMISE_H_
