// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The proof of a function's Guarantee, and the stand-in made of it.
#ifndef BEDROCK_PROOF_GUARANTEED_H_
#define BEDROCK_PROOF_GUARANTEED_H_

#include <array>
#include <bit>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <tuple>
#include <type_traits>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "absl/types/optional_ref.h"
#include "bedrock/guarantee.h"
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
inline constexpr bool kIsOfAnyBytes<absl::StatusCode> = true;

// Also what the functions of T never make, such as an enum without a name.
template <typename T>
  requires kIsOfAnyBytes<T>
struct AnyOf<T> {
  static_assert(std::is_trivially_copyable_v<T> &&
                std::has_unique_object_representations_v<T>);

  static T Make(const void *absl_nonnull /*name*/) {
    std::array<std::byte, sizeof(T)> bytes = {};
    CrucibleHavocMemory(bytes.data(), bytes.size());
    return std::bit_cast<T>(bytes);
  }
  static bool CanMake(const T &) { return true; }
  static bool IsSet(const T &value) {
    using Word = uint32_t;
    return std::apply(
        [](const auto &...word) { return (... && IsSetNumber(word)); },
        std::bit_cast<std::array<Word, sizeof(T) / sizeof(Word)>>(value));
  }
};

// A view of any place. Only for bedrock/equivalence: crux has no address that
// is any, so each of its proofs that comes to one fails (guarantee_example).
template <typename T>
struct AnyOf<std::span<T>> {
  static std::span<T> Make(const void *absl_nonnull /*name*/) {
    std::array<std::byte, sizeof(std::span<T>)> bytes = {};
    CrucibleHavocMemory(bytes.data(), bytes.size());
    return std::bit_cast<std::span<T>>(bytes);
  }
  static bool CanMake(std::span<T>) { return true; }
  static bool IsSet(std::span<T> value) {
    return IsSetNumber(value.data()) && IsSetNumber(value.size());
  }
};

// Also a bool.
template <std::unsigned_integral T>
struct AnyOf<T> {
  static T Make(const void *absl_nonnull name) {
    if constexpr (sizeof(T) > sizeof(uint32_t)) {
      return Any64(name);
    } else {
      return static_cast<T>(Any32UpTo(name, std::numeric_limits<T>::max()));
    }
  }
  static bool CanMake(T) { return true; }
  static bool IsSet(T value) { return IsSetNumber(value); }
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

// The members that a guarantee need not have (guarantee.h).
template <auto function, typename... Arguments>
concept HasRequires = requires(Arguments &...arguments) {
  { Guarantee<function>::Requires(arguments...) } -> std::same_as<bool>;
};
template <auto function, typename... Arguments>
concept HasChanges = requires(Arguments &...arguments) {
  Guarantee<function>::Changes(arguments...);
};
template <auto function, typename... Arguments>
concept HasBefore = requires(Arguments &...arguments) {
  Guarantee<function>::Before(arguments...);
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
struct GuaranteedOfType;
template <typename Answer, typename... Arguments, auto function>
struct GuaranteedOfType<Answer(Arguments...), function> {
  static constexpr bool kHasRequires = HasRequires<function, Arguments...>;
  static constexpr bool kHasChanges = HasChanges<function, Arguments...>;
  static constexpr bool kHasBefore = HasBefore<function, Arguments...>;
  // Whether it says more than crux proves.
  static constexpr bool kSaysMore = kHasRequires || kHasChanges || kHasBefore;
  static_assert(kHasChanges || (!CanChange<Arguments> && ...),
                "the function can change an argument, which its stand-in does "
                "not; fix: say what in `Changes`, or have it answer with the "
                "changed one");

  // The members of the guarantee, or what is so without one.
  static bool MayBeCalled(Arguments &...arguments) {
    if constexpr (kHasRequires) {
      return Guarantee<function>::Requires(arguments...);
    } else {
      return true;
    }
  }
  static auto Changes(Arguments &...arguments) {
    if constexpr (kHasChanges) {
      return Guarantee<function>::Changes(arguments...);
    } else {
      return std::array<Bytes, 0>();
    }
  }
  // In a tuple, which is empty without the member.
  static auto Before(Arguments &...arguments) {
    if constexpr (kHasBefore) {
      return std::make_tuple(Guarantee<function>::Before(arguments...));
    } else {
      return std::tuple<>();
    }
  }

  // The claims of bedrock/equivalence: each is true whatever it is given, and
  // the three say that `function` does no more than StandIn. But nothing says
  // that `function` frees nothing, nor that it ends.
  static bool KeepsItsGuarantee(Arguments... arguments) {
    if (!MayBeCalled(arguments...)) return true;
    auto before = Before(arguments...);
    Answer answer = function(arguments...);
    auto allows = [&](const auto &...was) {
      return Guarantee<function>::Allows(arguments..., answer, was...);
    };
    return AnyOf<Answer>::IsSet(answer) && AnyOf<Answer>::CanMake(answer) &&
           std::apply(allows, before);
  }
  // `place` is that of any byte there is.
  static bool ChangesNoMore(Arguments... arguments,
                            const std::byte *absl_nonnull place) {
    if (!MayBeCalled(arguments...)) return true;
    if (IsIn(Changes(arguments...), place)) return true;
    std::byte was = *place;
    static_cast<void>(function(arguments...));
    return *place == was;
  }
  // It may leave any of them as it was, so this is that it leaves none unset
  // that was set. Of a byte that was not, the caller's proof knows that it may
  // still be so (GoOnWithAny in bedrock/equivalence/check.cc).
  static bool SetsWhatItChanges(Arguments... arguments,
                                const std::byte *absl_nonnull place) {
    if (!MayBeCalled(arguments...)) return true;
    if (!IsIn(Changes(arguments...), place)) return true;
    static_cast<void>(function(arguments...));
    return IsSetNumber(*place);
  }

  // The body of a PROVED_TEST: `function` keeps its guarantee, whatever it is
  // given, and its stand-in can give the same answer. The answer is what it
  // gave, to look at further.
  static Answer Check(const std::remove_cvref_t<Arguments> &...arguments) {
    static_assert(
        !kSaysMore,
        "crux proves a guarantee of the answer alone; fix: prove it by "
        "bedrock/equivalence");
    Answer answer = function(arguments...);
    bool kept = Guarantee<function>::Allows(arguments..., answer);
    EXPECT_TRUE(kept);
    bool is_one_of_the_stand_in = AnyOf<Answer>::CanMake(answer);
    EXPECT_TRUE(is_one_of_the_stand_in);
    return answer;
  }
  // Whether it kept its guarantee, given anything: if that is never so, it
  // never answers, and what Check checks is true of nothing.
  static bool Keeps() {
    return std::apply(
        [](const auto &...arguments) {
          return Guarantee<function>::Allows(arguments..., Check(arguments...));
        },
        std::tuple{AnyOf<std::remove_cvref_t<Arguments>>::Make("argument")...});
  }

  // Any answer that the guarantee allows, and any bytes where it says so.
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
      return Guarantee<function>::Allows(arguments..., answer, was...);
    };
    CrucibleAssume(static_cast<uint8_t>(std::apply(allows, before)), __FILE__,
                   0);
    return answer;
  }
};

template <auto function>
using Guaranteed =
    GuaranteedOfType<std::remove_pointer_t<decltype(function)>, function>;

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
    .stand_in = reinterpret_cast<const void *>(&Guaranteed<function>::StandIn)};

// The program of a guarantee_proof (bedrock/equivalence/equivalence.bzl) has
//
//   template struct bedrock::ClaimsOf<&F>;
//
// by which its claims are found, and what they are of (guarantees.h there).
template <auto function>
struct ClaimsOf {
  struct Names {
    const void *absl_nonnull real;
    const void *absl_nonnull stand_in;
    const void *absl_nonnull keeps_its_guarantee;
    const void *absl_nonnull changes_no_more;
    const void *absl_nonnull sets_what_it_changes;
  };
  static const Names kNames;
};
template <auto function>
const ClaimsOf<function>::Names ClaimsOf<function>::kNames = {
    .real = reinterpret_cast<const void *>(function),
    .stand_in = reinterpret_cast<const void *>(&Guaranteed<function>::StandIn),
    .keeps_its_guarantee = reinterpret_cast<const void *>(
        &Guaranteed<function>::KeepsItsGuarantee),
    .changes_no_more =
        reinterpret_cast<const void *>(&Guaranteed<function>::ChangesNoMore),
    .sets_what_it_changes = reinterpret_cast<const void *>(
        &Guaranteed<function>::SetsWhatItChanges)};

}  // namespace bedrock

#endif  // BEDROCK_PROOF_GUARANTEED_H_
