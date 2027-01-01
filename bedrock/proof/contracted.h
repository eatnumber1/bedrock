// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The proof of a function's Contract, and the stand-in made of it.
#ifndef BEDROCK_PROOF_CONTRACTED_H_
#define BEDROCK_PROOF_CONTRACTED_H_

#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <tuple>
#include <type_traits>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "absl/types/optional_ref.h"
#include "bedrock/contract.h"
#include "bedrock/equivalence/object.h"
#include "bedrock/proof/crucible.h"
#include "bedrock/proof/proved_test.h"
#include "bedrock/status.h"
#include "gtest/gtest.h"

namespace bedrock {

// True, by a way that depends on `value`: bedrock/equivalence fails if nothing
// has set it.
template <typename T>
bool IsSetNumber(T value) {
  if (value == T()) return true;
  return true;
}

// AnyOf<T>::Make(name) is any value of T. It must be able to give each one, or
// say here which not: a proof is of those that it gives, and a stand-in answers
// with no other. A type that is not here needs a specialization.
// AnyOf<T>::CanMake(value) is whether Make gives `value`, but for the text of
// an error. A function that answers with another has no proof, or its callers'
// proofs would not know that answer. Nor has a caller that gives another as an
// argument: the function's own proof is not of it.
// AnyOf<T>::IsSet(value) is IsSetNumber of each part of `value` that Make sets.
template <typename T>
struct AnyOf;

template <>
struct AnyOf<int> {
  static int Make(const void *absl_nonnull name) {
    return static_cast<int>(Any32(name));
  }
  static bool CanMake(int) { return true; }
  static bool IsSet(int value) { return IsSetNumber(value); }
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

template <>
struct AnyOf<size_t> {
  static size_t Make(const void *absl_nonnull name) { return Any64(name); }
  static bool CanMake(size_t) { return true; }
  static bool IsSet(size_t value) { return IsSetNumber(value); }
};

template <typename T>
struct AnyOf<std::optional<T>> {
  static std::optional<T> Make(const void *absl_nonnull name) {
    if (Either("none")) return std::nullopt;
    return AnyOf<T>::Make(name);
  }
  static bool CanMake(absl::optional_ref<const T> value) {
    return !value.has_value() || AnyOf<T>::CanMake(*value);
  }
  static bool IsSet(absl::optional_ref<const T> value) {
    return !value.has_value() || AnyOf<T>::IsSet(*value);
  }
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

// The members that a contract need not have (contract.h).
template <auto function, typename... Arguments>
concept HasRequires = requires(Arguments &...arguments) {
  { Contract<function>::Requires(arguments...) } -> std::same_as<bool>;
};
template <auto function, typename... Arguments>
concept HasChanges = requires(Arguments &...arguments) {
  Contract<function>::Changes(arguments...);
};
template <auto function, typename... Arguments>
concept HasBefore = requires(Arguments &...arguments) {
  Contract<function>::Before(arguments...);
};

// Whether `place` is one of `changes`.
template <size_t n>
bool IsIn(const std::array<Bytes, n> &changes,
          const std::byte *absl_nonnull place) {
  auto is_in = [&](const Bytes &bytes) {
    // Their numbers: the two may be of different objects.
    // NOLINTBEGIN(cppcoreguidelines-pro-type-reinterpret-cast): a number of it.
    auto at = reinterpret_cast<uintptr_t>(place);
    auto first = reinterpret_cast<uintptr_t>(bytes.first);
    // NOLINTEND(cppcoreguidelines-pro-type-reinterpret-cast)
    return at - first < bytes.size;
  };
  // No loop: a prover would need to be told how often it turns.
  return std::apply([&](const auto &...bytes) { return (... || is_in(bytes)); },
                    changes);
}

template <typename Type, auto function>
struct ContractedOfType;
template <typename Answer, typename... Arguments, auto function>
struct ContractedOfType<Answer(Arguments...), function> {
  static constexpr bool kHasRequires = HasRequires<function, Arguments...>;
  static constexpr bool kHasChanges = HasChanges<function, Arguments...>;
  static constexpr bool kHasBefore = HasBefore<function, Arguments...>;
  // Whether it says more than crux proves.
  static constexpr bool kSaysMore = kHasRequires || kHasChanges || kHasBefore;
  static_assert(kHasChanges || (!CanChange<Arguments> && ...),
                "the function can change an argument, which its stand-in does "
                "not; fix: say what in `Changes`, or have it answer with the "
                "changed one");

  // The members of the contract, or what is so without one.
  static bool MayBeCalled(Arguments &...arguments) {
    if constexpr (kHasRequires) {
      return Contract<function>::Requires(arguments...);
    } else {
      return true;
    }
  }
  static auto Changes(Arguments &...arguments) {
    if constexpr (kHasChanges) {
      return Contract<function>::Changes(arguments...);
    } else {
      return std::array<Bytes, 0>();
    }
  }
  // In a tuple, which is empty without the member.
  static auto Before(Arguments &...arguments) {
    if constexpr (kHasBefore) {
      return std::make_tuple(Contract<function>::Before(arguments...));
    } else {
      return std::tuple<>();
    }
  }

  // The claims of bedrock/equivalence: each is true whatever it is given, and
  // the three say that `function` does no more than StandIn. But nothing says
  // that `function` frees nothing, nor that it ends.
  static bool KeepsItsContract(Arguments... arguments) {
    if (!MayBeCalled(arguments...)) return true;
    auto before = Before(arguments...);
    Answer answer = function(arguments...);
    auto allows = [&](const auto &...was) {
      return Contract<function>::Allows(arguments..., answer, was...);
    };
    return AnyOf<Answer>::IsSet(answer) && AnyOf<Answer>::CanMake(answer) &&
           std::apply(allows, before);
  }
  // `place` is that of any byte that is set. Of one that is not, no proof of a
  // caller says anything.
  static bool ChangesNoMore(Arguments... arguments,
                            const std::byte *absl_nonnull place) {
    if (!bedrock_is_set(place, 1)) return true;
    if (!MayBeCalled(arguments...)) return true;
    if (IsIn(Changes(arguments...), place)) return true;
    std::byte was = *place;
    function(arguments...);
    return *place == was;
  }
  // What it need not have written is as set as before.
  static bool SetsWhatItChanges(Arguments... arguments,
                                const std::byte *absl_nonnull place) {
    if (!bedrock_is_set(place, 1)) return true;
    if (!MayBeCalled(arguments...)) return true;
    if (!IsIn(Changes(arguments...), place)) return true;
    function(arguments...);
    return bedrock_is_set(place, 1);
  }

  // The body of a PROVED_TEST: `function` keeps its contract, whatever it is
  // given, and its stand-in can give the same answer. The answer is what it
  // gave, to look at further.
  static Answer Check(const std::remove_cvref_t<Arguments> &...arguments) {
    static_assert(
        !kSaysMore,
        "crux proves a contract of the answer alone; fix: prove it by "
        "bedrock/equivalence");
    Answer answer = function(arguments...);
    bool kept = Contract<function>::Allows(arguments..., answer);
    EXPECT_TRUE(kept);
    bool is_one_of_the_stand_in = AnyOf<Answer>::CanMake(answer);
    EXPECT_TRUE(is_one_of_the_stand_in);
    return answer;
  }
  // Whether it kept its contract, given anything: if that is never so, it never
  // answers, and what Check checks is true of nothing.
  static bool Keeps() {
    return std::apply(
        [](const auto &...arguments) {
          return Contract<function>::Allows(arguments..., Check(arguments...));
        },
        std::tuple{AnyOf<std::remove_cvref_t<Arguments>>::Make("argument")...});
  }

  // Any answer that the contract allows, and any bytes where it says so.
  static Answer StandIn(Arguments... arguments) {
    if constexpr (kSaysMore) {
      bool may_be_called = MayBeCalled(arguments...);
      EXPECT_TRUE(may_be_called);
    } else {
      bool are_arguments_of_the_proof =
          (AnyOf<std::remove_cvref_t<Arguments>>::CanMake(arguments) && ...);
      EXPECT_TRUE(are_arguments_of_the_proof);
    }
    auto changes = Changes(arguments...);
    auto before = Before(arguments...);
    std::apply(
        [](const auto &...bytes) {
          (CrucibleHavocMemory(bytes.first, bytes.size), ...);
        },
        changes);
    Answer answer = AnyOf<Answer>::Make("answer");
    auto allows = [&](const auto &...was) {
      return Contract<function>::Allows(arguments..., answer, was...);
    };
    CrucibleAssume(static_cast<uint8_t>(std::apply(allows, before)), __FILE__,
                   0);
    return answer;
  }
};

template <auto function>
using Contracted =
    ContractedOfType<std::remove_pointer_t<decltype(function)>, function>;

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
    .stand_in = reinterpret_cast<const void *>(&Contracted<function>::StandIn)};

// The program of a contract_proof (bedrock/equivalence/equivalence.bzl) has
//
//   template struct bedrock::ClaimsOf<&F>;
//
// by which its claims are found, and what they are of (contracts.h there).
template <auto function>
struct ClaimsOf {
  struct Names {
    const void *absl_nonnull real;
    const void *absl_nonnull stand_in;
    const void *absl_nonnull keeps_its_contract;
    const void *absl_nonnull changes_no_more;
    const void *absl_nonnull sets_what_it_changes;
  };
  static const Names kNames;
};
template <auto function>
const ClaimsOf<function>::Names ClaimsOf<function>::kNames = {
    .real = reinterpret_cast<const void *>(function),
    .stand_in = reinterpret_cast<const void *>(&Contracted<function>::StandIn),
    .keeps_its_contract =
        reinterpret_cast<const void *>(&Contracted<function>::KeepsItsContract),
    .changes_no_more =
        reinterpret_cast<const void *>(&Contracted<function>::ChangesNoMore),
    .sets_what_it_changes = reinterpret_cast<const void *>(
        &Contracted<function>::SetsWhatItChanges)};

}  // namespace bedrock

#endif  // BEDROCK_PROOF_CONTRACTED_H_
