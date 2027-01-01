// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// That each stand-in of stand_ins/x86_64_counters.c does what its text does,
// whatever the registers and the memory have, and in every form that clang
// gives it. As in x86_64_stand_ins_test.cc, there is one thread.
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

#include "absl/base/nullability.h"
#include "bedrock/equivalence/proof_only/text_scene.h"
#include "bedrock/equivalence/stand_ins/x86_64_counters_code.h"
#include "bedrock/machine_code/x86_64.h"
#include "bedrock/proof/proved_test.h"

extern "C" {
void bedrock_stand_in_or_byte(uint8_t *absl_nonnull value, int number,
                              const uint8_t *absl_nonnull same);
void bedrock_stand_in_and_byte(uint8_t *absl_nonnull value, int number,
                               const uint8_t *absl_nonnull same);
void bedrock_stand_in_increment(int32_t *absl_nonnull value,
                                const int32_t *absl_nonnull same);
void bedrock_stand_in_increment_long(int64_t *absl_nonnull value,
                                     const int64_t *absl_nonnull same);
void bedrock_stand_in_decrement(int32_t *absl_nonnull value,
                                const int32_t *absl_nonnull same);
uint8_t bedrock_stand_in_decrement_to_0(int32_t *absl_nonnull value,
                                        const int32_t *absl_nonnull same);
void bedrock_stand_in_add_long(int64_t *absl_nonnull value, int64_t number,
                               const int64_t *absl_nonnull same);
uint8_t bedrock_stand_in_subtract_long_to_0(int64_t *absl_nonnull value,
                                            int64_t number,
                                            const int64_t *absl_nonnull same);
int32_t bedrock_stand_in_fetch_add(int32_t *absl_nonnull value, int32_t number,
                                   const int32_t *absl_nonnull same);
int64_t bedrock_stand_in_fetch_add_long(int64_t *absl_nonnull value,
                                        int64_t number,
                                        const int64_t *absl_nonnull same);
void *absl_nullable bedrock_stand_in_exchange(
    void *absl_nullable *absl_nonnull value, void *absl_nullable now,
    void *absl_nullable const *absl_nonnull same);
void *absl_nullable bedrock_stand_in_compare_exchange(
    uint64_t *absl_nonnull value, void *absl_nullable now,
    void *absl_nullable expected, const uint64_t *absl_nonnull same);
}

namespace bedrock {
namespace {

// What a text changes: one of the numbers in a word.
template <typename Number>
using Word = std::array<Number, kWordBytes / sizeof(Number)>;

// What a text did, and what its stand-in gave back.
template <typename Told>
struct Both {
  Ran ran;
  Told told = {};
};

// Runs `code` with the address of any Number of a word and with `second`, and
// has `stand_in` change the same one.
template <typename Number, typename StandIn>
auto CheckChanges(std::span<const uint8_t> code, uint64_t second,
                  StandIn stand_in) {
  constexpr uint32_t kLast = Word<Number>().size() - 1;
  size_t index = Any32UpTo("index", kLast);
  Ran ran = RunText(code, index * sizeof(Number), second);
  auto by_c = std::bit_cast<Word<Number>>(ran.before);
  auto told = stand_in(&by_c.at(index));
  EXPECT_TRUE(ran.after == std::bit_cast<uint64_t>(by_c));
  SOMETIMES(ran.after != ran.before);
  return Both<decltype(told)>{.ran = ran, .told = told};
}

// The same of a text that gives back nothing.
template <typename Number, typename StandIn>
void CheckOnlyChanges(std::span<const uint8_t> code, uint64_t second,
                      StandIn stand_in) {
  auto both =
      CheckChanges<Number>(code, second, [=](Number *absl_nonnull value) {
        stand_in(value);
        return true;
      });
  EXPECT_TRUE(both.ran.keeps_rax);
}

// The same of one that tells whether the number is 0 then.
template <typename Number, typename StandIn>
void CheckTellsOf0(std::span<const uint8_t> code, uint64_t second,
                   StandIn stand_in) {
  Both<uint8_t> both = CheckChanges<Number>(code, second, stand_in);
  auto is_0 = static_cast<uint8_t>(both.ran.rax);
  EXPECT_TRUE(is_0 == both.told);
  SOMETIMES(is_0 == 1);
}

// The same of one that adds, and gives back the number that was there.
template <typename Number, typename StandIn>
void CheckFetches(std::span<const uint8_t> code, StandIn stand_in) {
  uint64_t second = Any64("second");
  Both<Number> both =
      CheckChanges<Number>(code, second, [=](Number *absl_nonnull value) {
        return stand_in(value, static_cast<Number>(second));
      });
  EXPECT_TRUE(static_cast<Number>(both.ran.rax) == both.told);
}

// Any number that is a byte of an instruction, with its sign.
int8_t AnyByte() {
  return static_cast<int8_t>(
      Any32UpTo("byte", std::numeric_limits<uint8_t>::max()));
}

// `code` with `number` from `at` on.
template <typename Code, typename Number>
Code With(Code code, size_t at, Number number) {
  auto bytes = std::bit_cast<std::array<uint8_t, sizeof(Number)>>(number);
  for (size_t i = 0; i < bytes.size(); ++i) code.at(at + i) = bytes.at(i);
  return code;
}

// A byte that is changed with one in a register, and with one in the code.
template <typename Code, typename StandIn>
void CheckChangesByte(const Code &in_register, const Code &constant,
                      StandIn stand_in) {
  uint64_t second = Any64("second");
  auto with = [&](int number) {
    return [=](uint8_t *absl_nonnull value) { stand_in(value, number); };
  };
  CheckOnlyChanges<uint8_t>(in_register, second,
                            with(static_cast<int>(second)));
  int8_t number = AnyByte();
  CheckOnlyChanges<uint8_t>(With(constant, kNumberOfByte, number), second,
                            with(number));
}

// Runs `check` with each form of a text that has a second number of 64 bits:
// with the code, what is in the register, and the number.
template <typename Code, typename Constant, typename Wide, typename Check>
void ForEachForm(const Code &in_register, const Constant &constant,
                 const Wide &wide, Check check) {
  uint64_t second = Any64("second");
  check(std::span(in_register), second, static_cast<int64_t>(second));
  int8_t byte = AnyByte();
  Constant with_byte = With(constant, kNumberOfLong, byte);
  check(std::span(with_byte), second, byte);
  auto number = static_cast<int32_t>(Any32("number"));
  Wide with_number = With(wide, kNumberOfLong, number);
  check(std::span(with_number), second, number);
}

PROOF(X8664CountersTest, OrsAByte) {
  CheckChangesByte(kOrByte, kOrConstantByte,
                   [](uint8_t *absl_nonnull value, int number) {
                     bedrock_stand_in_or_byte(value, number, value);
                   });
}

PROOF(X8664CountersTest, AndsAByte) {
  CheckChangesByte(kAndByte, kAndConstantByte,
                   [](uint8_t *absl_nonnull value, int number) {
                     bedrock_stand_in_and_byte(value, number, value);
                   });
}

PROOF(X8664CountersTest, Increments) {
  CheckOnlyChanges<int32_t>(kIncrement, Any64("second"),
                            [](int32_t *absl_nonnull value) {
                              bedrock_stand_in_increment(value, value);
                            });
}

PROOF(X8664CountersTest, IncrementsALong) {
  CheckOnlyChanges<int64_t>(kIncrementLong, Any64("second"),
                            [](int64_t *absl_nonnull value) {
                              bedrock_stand_in_increment_long(value, value);
                            });
}

PROOF(X8664CountersTest, Decrements) {
  CheckOnlyChanges<int32_t>(kDecrement, Any64("second"),
                            [](int32_t *absl_nonnull value) {
                              bedrock_stand_in_decrement(value, value);
                            });
}

PROOF(X8664CountersTest, DecrementsTo0) {
  CheckTellsOf0<int32_t>(kDecrementTo0, Any64("second"),
                         [](int32_t *absl_nonnull value) {
                           return bedrock_stand_in_decrement_to_0(value, value);
                         });
}

PROOF(X8664CountersTest, AddsALong) {
  ForEachForm(
      kAddLong, kAddConstantLong, kAddWideConstantLong,
      [](std::span<const uint8_t> code, uint64_t second, int64_t number) {
        CheckOnlyChanges<int64_t>(
            code, second, [=](int64_t *absl_nonnull value) {
              bedrock_stand_in_add_long(value, number, value);
            });
      });
}

PROOF(X8664CountersTest, SubtractsALongTo0) {
  ForEachForm(
      kSubtractLongTo0, kSubtractConstantLongTo0, kSubtractWideConstantLongTo0,
      [](std::span<const uint8_t> code, uint64_t second, int64_t number) {
        CheckTellsOf0<int64_t>(code, second, [=](int64_t *absl_nonnull value) {
          return bedrock_stand_in_subtract_long_to_0(value, number, value);
        });
      });
}

PROOF(X8664CountersTest, FetchesAndAdds) {
  CheckFetches<int32_t>(
      kFetchAdd, [](int32_t *absl_nonnull value, int32_t number) {
        return bedrock_stand_in_fetch_add(value, number, value);
      });
}

PROOF(X8664CountersTest, FetchesAndAddsALong) {
  CheckFetches<int64_t>(
      kFetchAddLong, [](int64_t *absl_nonnull value, int64_t number) {
        return bedrock_stand_in_fetch_add_long(value, number, value);
      });
}

PROOF(X8664CountersTest, Exchanges) {
  uint64_t now = Any64("second");
  Ran ran = RunText(kExchange, /*offset=*/0, now);
  auto *by_c = std::bit_cast<void *>(ran.before);
  void *old =
      bedrock_stand_in_exchange(&by_c, std::bit_cast<void *>(now), &by_c);
  EXPECT_TRUE(ran.after == std::bit_cast<uint64_t>(by_c));
  EXPECT_TRUE(ran.rax == std::bit_cast<uint64_t>(old));
  SOMETIMES(ran.after != ran.before);
}

PROOF(X8664CountersTest, ComparesAndExchanges) {
  uint64_t now = Any64("second");
  Ran ran = RunText(kCompareExchange, /*offset=*/0, now);
  uint64_t by_c = ran.before;
  void *old = bedrock_stand_in_compare_exchange(
      &by_c, std::bit_cast<void *>(now), std::bit_cast<void *>(ran.third),
      &by_c);
  EXPECT_TRUE(ran.after == by_c);
  EXPECT_TRUE(ran.rax == std::bit_cast<uint64_t>(old));
  SOMETIMES(ran.after != ran.before);
  SOMETIMES(ran.rax != ran.third);
}

}  // namespace
}  // namespace bedrock
