// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The proof of a function's Guarantee, and the stand-in made of it.
#ifndef BEDROCK_PROOF_GUARANTEED_H_
#define BEDROCK_PROOF_GUARANTEED_H_

#include <algorithm>
#include <array>
#include <bit>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <tuple>
#include <type_traits>
#include <utility>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "absl/types/optional_ref.h"
#include "bedrock/equivalence/object.h"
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

template <std::signed_integral T>
struct AnyOf<T> {
  static T Make(const void *absl_nonnull name) {
    return static_cast<T>(AnyOf<std::make_unsigned_t<T>>::Make(name));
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

template <auto function, typename... Arguments>
concept HasFills = requires(Arguments &...arguments) {
  Guarantee<function>::Fills(arguments...);
};
template <auto function, typename... Arguments>
concept HasReads = requires(Arguments &...arguments) {
  Guarantee<function>::Reads(arguments...);
};

// Reads any one of `bytes`. Of a proof that gives less memory, or has not set
// all of them, crux says so.
inline bool AreSet(std::span<const char> bytes) {
  auto index = AnyOf<size_t>::Make("the byte that is read");
  if (index >= bytes.size()) return true;
  const volatile char &byte = bytes[index];
  return IsSetNumber(int{byte});
}
// Writes any bytes. Of a proof that gives less memory, crux says so. There may
// be none at all at no address.
inline void WriteAny(std::span<char> bytes) {
  if (!bytes.empty()) CrucibleHavocMemory(bytes.data(), bytes.size());
}
// The bytes after the first `filled` are as they were on one way, and any on
// another: so nothing is known of them, not even that they are set.
inline void Fill(std::span<char> bytes, size_t filled) {
  WriteAny(bytes.first(filled));
  if (Either("the rest is changed")) WriteAny(bytes.subspan(filled));
}
// The same of several, one after another.
template <std::ranges::range Parts>
  requires(!std::convertible_to<Parts, std::span<const char>>)
bool AreSet(Parts parts) {
  return std::ranges::all_of(
      parts, [](std::span<const char> part) { return AreSet(part); });
}
void Fill(std::ranges::range auto parts, size_t filled) {
  for (std::span<char> part : parts) {
    // Two ways, as clang writes a subtraction that stops at 0 in a form that
    // crux does not know (llvm.usub.sat).
    if (filled > part.size()) {
      WriteAny(part);
      filled -= part.size();
    } else {
      Fill(part, filled);
      filled = 0;
    }
  }
}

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

// The type of a function, and of a member with its object as the first
// argument, which is how x86-64 passes it. No other form has a guarantee: that
// is an error of the compiler.
template <typename Function>
struct TypeOf;
template <typename Answer, typename... Arguments, bool is_noexcept>
struct TypeOf<Answer(Arguments...) noexcept(is_noexcept)> {
  using Type = Answer(Arguments...);
};
template <typename Answer, typename Self, typename... Arguments,
          bool is_noexcept>
struct TypeOf<Answer (Self::*)(Arguments...) noexcept(is_noexcept)> {
  using Type = Answer(Self &, Arguments...);
};
template <typename Answer, typename Self, typename... Arguments,
          bool is_noexcept>
struct TypeOf<Answer (Self::*)(Arguments...) const noexcept(is_noexcept)> {
  using Type = Answer(const Self &, Arguments...);
};
template <typename Answer, typename Self, typename... Arguments,
          bool is_noexcept>
struct TypeOf<Answer (Self::*)(Arguments...) && noexcept(is_noexcept)> {
  using Type = Answer(Self &, Arguments...);
};
template <auto function>
using FunctionType = TypeOf<std::remove_pointer_t<decltype(function)>>::Type;

// What a claim has as its parameter for an argument: for a reference the
// address, as clang says of a reference that its object is there.
template <typename Argument>
using OfClaim =
    std::conditional_t<std::is_reference_v<Argument>,
                       std::remove_reference_t<Argument> *, Argument>;
// The argument itself, by which a claim reads it too.
template <typename Argument>
std::remove_reference_t<Argument> &ArgumentOf(OfClaim<Argument> &given) {
  if constexpr (std::is_reference_v<Argument>) {
    return *given;
  } else {
    return given;
  }
}
// Whether `place` is that of a whole object, if the argument is a reference.
template <typename Argument>
bool IsThere(const void *absl_nullable place) {
  if constexpr (std::is_reference_v<Argument>) {
    using Object = std::remove_reference_t<Argument>;
    return place != nullptr && bedrock_has_object(place, sizeof(Object));
  } else {
    return true;
  }
}
// The same of the address that a claim was given, which is any. A call has to
// have the object at a multiple of its alignment too.
template <typename Argument>
bool IsGiven(const OfClaim<Argument> &given) {
  if constexpr (std::is_reference_v<Argument>) {
    using Object = std::remove_reference_t<Argument>;
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): a number of
    // it.
    auto number = reinterpret_cast<uintptr_t>(given);
    return (number & (alignof(Object) - 1)) == 0 && IsThere<Argument>(given);
  } else {
    return true;
  }
}

template <typename Type, auto function>
struct GuaranteedOfType;
template <typename Answer, typename... Arguments, auto function>
struct GuaranteedOfType<Answer(Arguments...), function> {
  static constexpr bool kIsMember =
      std::is_member_function_pointer_v<decltype(function)>;
  static constexpr bool kAnswers = !std::is_void_v<Answer>;
  static constexpr bool kHasRequires = HasRequires<function, Arguments...>;
  static constexpr bool kHasChanges = HasChanges<function, Arguments...>;
  static constexpr bool kHasBefore = HasBefore<function, Arguments...>;
  static constexpr bool kHasFills = HasFills<function, Arguments...>;
  static constexpr bool kHasReads = HasReads<function, Arguments...>;
  // Whether it says more than crux proves.
  static constexpr bool kSaysMore = kHasRequires || kHasChanges || kHasBefore ||
                                    kHasFills || kHasReads || kIsMember ||
                                    !kAnswers;
  static_assert(kHasChanges || (!CanChange<Arguments> && ...),
                "the function can change an argument, which its stand-in does "
                "not; fix: say what in `Changes`, or have it answer with the "
                "changed one");

  // Whether each argument that is a reference has its object, at `places`. A
  // guarantee that crux proves does not ask it: crux can't read the question.
  template <typename... Places>
  static bool AreThere(Places... places) {
    if constexpr (kSaysMore) {
      return (IsThere<Arguments>(static_cast<const void *>(places)) && ...);
    } else {
      return true;
    }
  }

  static bool AreGiven(const OfClaim<Arguments> &...given) {
    if constexpr (kSaysMore) {
      return (IsGiven<Arguments>(given) && ...);
    } else {
      return true;
    }
  }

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

  template <typename Self, typename... Others>
  static Answer CallMember(Self &self, Others &...others) {
    if constexpr (requires { (self.*function)(others...); }) {
      return (self.*function)(others...);
    } else {
      return (std::move(self).*function)(others...);
    }
  }
  static Answer Call(Arguments &...arguments) {
    if constexpr (kIsMember) {
      return CallMember(arguments...);
    } else {
      return function(arguments...);
    }
  }

  // The claims of bedrock/equivalence: each is true whatever it is given, and
  // the three say that `function` does no more than StandIn. But nothing says
  // that `function` frees nothing, nor that it ends.
  static bool KeepsItsGuarantee(OfClaim<Arguments>... given) {
    if (!AreGiven(given...)) return true;
    return KeepsIt(ArgumentOf<Arguments>(given)...);
  }
  // `place` is that of any byte there is. An invariant may name it and `was`.
  static bool ChangesNoMore(OfClaim<Arguments>... given,
                            const std::byte *absl_nonnull place) {
    if (!AreGiven(given...)) return true;
    if (!MayBeCalled(ArgumentOf<Arguments>(given)...)) return true;
    if (IsIn(Changes(ArgumentOf<Arguments>(given)...), place)) return true;
    std::byte was = *place;
    static_cast<void>(Call(ArgumentOf<Arguments>(given)...));
    return *place == was;
  }
  // It may leave any of them as it was, so this is that it leaves none unset
  // that was set. Of a byte that was not, the caller's proof knows that it may
  // still be so (GoOnWithAny in bedrock/equivalence/check.cc).
  static bool SetsWhatItChanges(OfClaim<Arguments>... given,
                                const std::byte *absl_nonnull place) {
    if (!AreGiven(given...)) return true;
    if (!MayBeCalled(ArgumentOf<Arguments>(given)...)) return true;
    if (!IsIn(Changes(ArgumentOf<Arguments>(given)...), place)) return true;
    static_cast<void>(Call(ArgumentOf<Arguments>(given)...));
    return IsSetNumber(*place);
  }

  // The same of arguments that are there.
  static bool KeepsIt(Arguments &...arguments) {
    if (!MayBeCalled(arguments...)) return true;
    auto before = Before(arguments...);
    if constexpr (kAnswers) {
      Answer answer = Call(arguments...);
      auto allows = [&](const auto &...was) {
        return Guarantee<function>::Allows(arguments..., answer, was...);
      };
      return AnyOf<Answer>::IsSet(answer) && AnyOf<Answer>::CanMake(answer) &&
             std::apply(allows, before);
    } else {
      Call(arguments...);
      auto allows = [&](const auto &...was) {
        return Guarantee<function>::Allows(arguments..., was...);
      };
      return std::apply(allows, before);
    }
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
      // Not whether each is at a multiple of its alignment: that clang promises
      // of every call, and the proof of the caller checks what is promised.
      bool may_be_called =
          AreThere(std::addressof(arguments)...) && MayBeCalled(arguments...);
      EXPECT_TRUE(may_be_called);
    } else {
      bool are_arguments_of_the_proof =
          (AnyOf<std::remove_cvref_t<Arguments>>::CanMake(arguments) && ...);
      EXPECT_TRUE(are_arguments_of_the_proof);
    }
    if constexpr (kHasReads) {
      bool is_set_what_it_reads =
          AreSet(Guarantee<function>::Reads(arguments...));
      EXPECT_TRUE(is_set_what_it_reads);
    }
    auto changes = Changes(arguments...);
    auto before = Before(arguments...);
    std::apply(
        [](const auto &...bytes) {
          (CrucibleHavocMemory(bytes.first, bytes.size), ...);
        },
        changes);
    auto assume = [&](auto &...answer) {
      auto allows = [&](const auto &...was) {
        return Guarantee<function>::Allows(arguments..., answer..., was...);
      };
      CrucibleAssume(static_cast<uint8_t>(std::apply(allows, before)), __FILE__,
                     0);
    };
    if constexpr (kAnswers) {
      Answer answer = AnyOf<Answer>::Make("answer");
      // `Allows` finds the memory as the function leaves it.
      if constexpr (kHasFills) {
        Fill(Guarantee<function>::Fills(arguments...),
             Guarantee<function>::Filled(arguments..., answer));
      }
      assume(answer);
      // For the proofs of its callers, and no part of what it says. It gets
      // what `Before` gave, as `Allows` does.
      if constexpr (requires { &Guarantee<function>::Keep; }) {
        auto keep = [&](const auto &...was) {
          Guarantee<function>::Keep(arguments..., answer, was...);
        };
        std::apply(keep, before);
      }
      return answer;
    } else {
      assume();
    }
  }
};

template <auto function>
using Guaranteed = GuaranteedOfType<FunctionType<function>, function>;

// A library of a proof's `stand_ins` has, for each function,
//
//   template struct bedrock::StandInFor<&F>;
//
// The program that makes crux's module finds the two names in it, and puts the
// second in place of the first (stand_ins.h). `real` keeps the type of the
// function: C++ makes no other constant of a member.
template <auto function>
struct StandInFor {
  struct Names {
    std::array<decltype(function), 1> real;
    const void *absl_nonnull stand_in;
  };
  static const Names kNames;
};
template <auto function>
const StandInFor<function>::Names StandInFor<function>::kNames = {
    .real = {function},
    .stand_in = reinterpret_cast<const void *>(&Guaranteed<function>::StandIn)};

// The program of a guarantee_proof (bedrock/equivalence/equivalence.bzl) has
//
//   template struct bedrock::ClaimsOf<&F>;
//
// by which its claims are found, and what they are of (guarantees.h there).
template <auto function>
struct ClaimsOf {
  static_assert(!Guaranteed<function>::kHasFills &&
                    !Guaranteed<function>::kHasReads,
                "no claim speaks of what a function fills or reads");
  struct Names {
    std::array<decltype(function), 1> real;
    const void *absl_nonnull stand_in;
    const void *absl_nonnull keeps_its_guarantee;
    const void *absl_nonnull changes_no_more;
    const void *absl_nonnull sets_what_it_changes;
  };
  static const Names kNames;
};
template <auto function>
const ClaimsOf<function>::Names ClaimsOf<function>::kNames = {
    .real = {function},
    .stand_in = reinterpret_cast<const void *>(&Guaranteed<function>::StandIn),
    .keeps_its_guarantee = reinterpret_cast<const void *>(
        &Guaranteed<function>::KeepsItsGuarantee),
    .changes_no_more =
        reinterpret_cast<const void *>(&Guaranteed<function>::ChangesNoMore),
    .sets_what_it_changes = reinterpret_cast<const void *>(
        &Guaranteed<function>::SetsWhatItChanges)};

}  // namespace bedrock

#endif  // BEDROCK_PROOF_GUARANTEED_H_
