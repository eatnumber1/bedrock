// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The proof of a function's Promise, and the stand-in made of it.
#ifndef BEDROCK_PROOF_PROMISED_H_
#define BEDROCK_PROOF_PROMISED_H_

#include <cstdint>
#include <tuple>
#include <type_traits>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "bedrock/promise.h"
#include "bedrock/proof/crucible.h"
#include "bedrock/proof/proved_test.h"
#include "bedrock/status.h"
#include "gtest/gtest.h"

namespace bedrock {

// AnyOf<T>::Make(name) is any value of T. It must be able to give each one, or
// say here which not: a proof is of those that it gives, and a stand-in answers
// with no other. A type that is not here needs a specialization.
// AnyOf<T>::CanMake(value) is whether Make gives `value`, but for the text of
// an error. A function that answers with another has no proof, or its callers'
// proofs would not know that answer. Nor has a caller that gives another as an
// argument: the function's own proof is not of it.
template <typename T>
struct AnyOf;

template <>
struct AnyOf<int> {
  static int Make(const void *absl_nonnull name) {
    return static_cast<int>(Any32(name));
  }
  static bool CanMake(int) { return true; }
};

// Any, with the quarters of a nanosecond that a Duration counts in.
template <>
struct AnyOf<absl::Duration> {
  static absl::Duration Make(const void *absl_nonnull name) {
    // By definition: 10^9.
    constexpr uint32_t kNanosecondsInSecond = 1'000'000'000;
    if (Either("infinite")) {
      return Either("negative") ? -absl::InfiniteDuration()
                                : absl::InfiniteDuration();
    }
    absl::Duration whole =
        absl::Seconds(static_cast<int64_t>(Any64(name))) +
        absl::Nanoseconds(Any32UpTo("nanoseconds", kNanosecondsInSecond - 1));
    // source: absl/time/time.h: a tick is a quarter of a nanosecond.
    constexpr int kTicks = 4;
    absl::Duration quarter = absl::Nanoseconds(1) / kTicks;
    return whole + (Either("half") ? 2 * quarter : absl::ZeroDuration()) +
           (Either("quarter") ? quarter : absl::ZeroDuration());
  }
  static bool CanMake(absl::Duration) { return true; }
};

// An error of any code of Abseil's, never OK. Not one with a text, a payload or
// an errno.
struct AnyError {
  static absl::Status Make() {
    constexpr auto kLastCode =
        static_cast<uint32_t>(absl::StatusCode::kUnauthenticated);
    // The likely one by a choice of its own, for the few values of gtest's run.
    auto code = Either("internal") ? absl::StatusCode::kInternal
                                   : static_cast<absl::StatusCode>(
                                         1 + Any32UpTo("code", kLastCode - 1));
    return {code, ""};
  }
};

template <typename T>
struct AnyOf<absl::StatusOr<T>> {
  static absl::StatusOr<T> Make(const void *absl_nonnull name) {
    if (Either("an error")) return AnyError::Make();
    return AnyOf<T>::Make(name);
  }
  static bool CanMake(const absl::StatusOr<T> &value) {
    if (value.ok()) return AnyOf<T>::CanMake(*value);
    return !GetErrnoFromStatus(value.status()).ok();
  }
};

// Whether a function that has a parameter of this type can change what it was
// given.
template <typename Parameter>
concept CanChange = std::is_lvalue_reference_v<Parameter> &&
                    !std::is_const_v<std::remove_reference_t<Parameter>>;

template <typename Type, auto function>
struct PromisedOfType;
template <typename Answer, typename... Arguments, auto function>
struct PromisedOfType<Answer(Arguments...), function> {
  static_assert((!CanChange<Arguments> && ...),
                "the function can change an argument, which its stand-in does "
                "not; fix: have it answer with the changed one");

  // The body of a PROVED_TEST: `function` keeps its promise, whatever it is
  // given, and its stand-in can give the same answer. The answer is what it
  // gave, to look at further.
  static Answer Check(const std::remove_cvref_t<Arguments> &...arguments) {
    Answer answer = function(arguments...);
    bool kept = Promise<function>::Allows(arguments..., answer);
    EXPECT_TRUE(kept);
    bool is_one_of_the_stand_in = AnyOf<Answer>::CanMake(answer);
    EXPECT_TRUE(is_one_of_the_stand_in);
    return answer;
  }
  // Whether it kept its promise, given anything: if that is never so, it never
  // answers, and what Check checks is true of nothing.
  static bool Keeps() {
    return std::apply(
        [](const auto &...arguments) {
          return Promise<function>::Allows(arguments..., Check(arguments...));
        },
        std::tuple{AnyOf<std::remove_cvref_t<Arguments>>::Make("argument")...});
  }

  // Any answer that the promise allows.
  static Answer StandIn(Arguments... arguments) {
    bool are_arguments_of_the_proof =
        (AnyOf<std::remove_cvref_t<Arguments>>::CanMake(arguments) && ...);
    EXPECT_TRUE(are_arguments_of_the_proof);
    Answer answer = AnyOf<Answer>::Make("answer");
    CrucibleAssume(
        static_cast<uint8_t>(Promise<function>::Allows(arguments..., answer)),
        __FILE__, 0);
    return answer;
  }
};

template <auto function>
using Promised =
    PromisedOfType<std::remove_pointer_t<decltype(function)>, function>;

// A library of a proof's `stand_ins` has, for each function,
//
//   template struct bedrock::StandInFor<&F>;
//
// The program that makes crux's module finds the two names in it, and puts the
// second in place of the first (stand_ins.h).
template <auto function>
struct StandInFor {
  struct Names {
    const void *absl_nonnull real;
    const void *absl_nonnull stand_in;
  };
  static const Names kNames;
};
template <auto function>
const StandInFor<function>::Names StandInFor<function>::kNames = {
    .real = reinterpret_cast<const void *>(function),
    .stand_in = reinterpret_cast<const void *>(&Promised<function>::StandIn)};

}  // namespace bedrock

#endif  // BEDROCK_PROOF_PROMISED_H_
