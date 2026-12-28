// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Terms simplify what they are given, and a wrong simplification could prove
// anything. So random terms are made beside the numbers that they stand for,
// and what became of them has to be the same number, here and for Z3.
//
// No proof: one was tried (2026-12-28), that the sum of two constants is a
// constant, for any two. crux-llvm stops as soon as a term is
// kept, since absl::flat_hash_set takes the addresses of terms, and of its own
// seed, for numbers. That Z3 finds the same is a check of another program,
// which no proof can have. What needs no term is proven: numbers_test.cc.
#include "bedrock/equivalence/term.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <random>
#include <string>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "bedrock/equivalence/solver.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock::equivalence {
namespace {

using ::testing::HasSubstr;

constexpr std::array kWidths = {1, 8, 16, 32, 64};
constexpr int kByte = 8;
constexpr uint64_t kArea = 32;
constexpr uint64_t kAreaBegin = 0x7000;

// The bytes at kAreaBegin.
using Area = std::array<uint8_t, kArea>;

uint64_t Reference(Op op, int width, uint64_t a, uint64_t b) {
  auto signed_a = SignedBits(a, width);
  auto signed_b = SignedBits(b, width);
  bool is_long = b >= static_cast<uint64_t>(width);
  switch (op) {
    case Op::kMultiply:
      return Bits(a * b, width);
    case Op::kUnsignedDivide:
      return a / b;
    case Op::kUnsignedRemainder:
      return a % b;
    case Op::kAnd:
      return a & b;
    case Op::kOr:
      return a | b;
    case Op::kXor:
      return a ^ b;
    case Op::kShiftLeft:
      return is_long ? 0 : Bits(a << b, width);
    case Op::kShiftRight:
      return is_long ? 0 : a >> b;
    case Op::kArithmeticShiftRight:
      return Bits(static_cast<uint64_t>(signed_a >> (is_long ? 63 : b)), width);
    case Op::kEqual:
      return a == b ? 1 : 0;
    case Op::kUnsignedLess:
      return a < b ? 1 : 0;
    case Op::kSignedLess:
      return signed_a < signed_b ? 1 : 0;
    default:
      ADD_FAILURE() << "no operation of two numbers";
      return 0;
  }
}

// The number that a term is, where each symbol has its number.
class Evaluator {
 public:
  explicit Evaluator(std::map<std::string, uint64_t> symbols)
      : symbols_(std::move(symbols)) {}

  uint64_t Number(TermRef term) const {
    auto of = [&](size_t i) { return Number(term->arguments[i]); };
    switch (term->op) {
      case Op::kConstant:
        return term->value;
      case Op::kSymbol:
        return symbols_.at(term->name);
      case Op::kLinear: {
        uint64_t sum = term->value;
        for (size_t i = 0; i < term->arguments.size(); ++i) {
          sum += term->coefficients[i] * of(i);
        }
        return Bits(sum, term->width);
      }
      case Op::kChoose:
        return of(0) != 0 ? of(1) : of(2);
      case Op::kZeroExtend:
        return of(0);
      case Op::kSignExtend:
        return Bits(
            static_cast<uint64_t>(SignedBits(of(0), term->arguments[0]->width)),
            term->width);
      case Op::kExtract:
        return Bits(of(0) >> term->value, term->width);
      case Op::kLoad: {
        uint64_t address = of(1);
        uint64_t number = 0;
        for (int i = term->width / kByte; i-- > 0;) {
          number = number << kByte |
                   Byte(term->arguments[0], address + static_cast<uint64_t>(i));
        }
        return number;
      }
      default:
        return Reference(term->op, term->arguments[0]->width, of(0), of(1));
    }
  }

 private:
  uint64_t Byte(TermRef memory, uint64_t address) const {
    if (memory->op == Op::kAnyMemory) {
      ADD_FAILURE() << "read outside of the area";
      return 0;
    }
    uint64_t distance = address - Number(memory->arguments[1]);
    switch (memory->op) {
      case Op::kStore: {
        TermRef stored = memory->arguments[2];
        if (distance >= static_cast<uint64_t>(stored->width / kByte)) break;
        return Bits(Number(stored) >> (distance * kByte), kByte);
      }
      case Op::kFill:
        if (distance >= Number(memory->arguments[2])) break;
        return Number(memory->arguments[3]);
      case Op::kCopy:
        if (distance >= Number(memory->arguments[4])) break;
        return Byte(memory->arguments[2],
                    Number(memory->arguments[3]) + distance);
      default:
        ADD_FAILURE() << "no memory";
        return 0;
    }
    return Byte(memory->arguments[0], address);
  }

  std::map<std::string, uint64_t> symbols_;
};

// Terms, each with the number that it has to be.
class RandomTerms {
 public:
  explicit RandomTerms(uint64_t seed) : random_(seed) {
    for (int width : kWidths) {
      for (int i = 0; i < 3; ++i)
        AddSymbol(width, Pick(4) == 0 ? 3 : random_());
      for (uint64_t value : {uint64_t{0}, uint64_t{1}, ~uint64_t{0}}) {
        Add(terms_.Constant(width, value), Bits(value, width));
      }
      auto half = static_cast<uint64_t>(width / 2);
      Add(terms_.Constant(width, half), Bits(half, width));
    }
    begin_ = terms_.Symbol(64, "begin");
    symbols_["begin"] = kAreaBegin;
    memory_ = terms_.Fill(terms_.AnyMemory("memory"), begin_,
                          terms_.Constant(64, kArea), terms_.Constant(8, 7));
    area_.fill(7);
  }

  void Step() {
    int width = kWidths[Pick(kWidths.size())];
    auto [a, x] = Any(width);
    auto [b, y] = Any(width);
    switch (Pick(10)) {
      case 0:
        return Add(terms_.Add(a, b), Bits(x + y, width));
      case 1:
        return Add(terms_.Subtract(a, b), Bits(x - y, width));
      case 2: {
        constexpr std::array kCompares = {Op::kUnsignedLess, Op::kSignedLess};
        Op op = kCompares[Pick(2)];
        return Add(terms_.Less(op, a, b), Reference(op, width, x, y));
      }
      case 3:
        return Add(terms_.Equal(a, b), x == y ? 1 : 0);
      case 4: {
        auto [condition, holds] = Any(1);
        return Add(terms_.Choose(condition, a, b), holds != 0 ? x : y);
      }
      case 5: {
        int wide = kWidths[Pick(kWidths.size())];
        if (wide <= width) return;
        Add(terms_.ZeroExtend(a, wide), x);
        return Add(terms_.SignExtend(a, wide),
                   Bits(static_cast<uint64_t>(SignedBits(x, width)), wide));
      }
      case 6: {
        int narrow = kWidths[Pick(kWidths.size())];
        if (narrow >= width) return;
        int first =
            static_cast<int>(Pick(static_cast<uint64_t>(width - narrow + 1)));
        return Add(terms_.Extract(a, first, narrow), Bits(x >> first, narrow));
      }
      case 7:
        return Remember(a, x);
      case 8:
        return Recall(width);
      default: {
        constexpr std::array kOperations = {Op::kMultiply,
                                            Op::kAnd,
                                            Op::kOr,
                                            Op::kXor,
                                            Op::kShiftLeft,
                                            Op::kShiftRight,
                                            Op::kArithmeticShiftRight,
                                            Op::kUnsignedDivide,
                                            Op::kUnsignedRemainder};
        Op op = kOperations[Pick(kOperations.size())];
        bool divides =
            op == Op::kUnsignedDivide || op == Op::kUnsignedRemainder;
        if (divides && y == 0) return;
        return Add(terms_.Binary(op, a, b), Reference(op, width, x, y));
      }
    }
  }

  const std::vector<std::pair<TermRef, uint64_t>> &all() const { return all_; }
  Evaluator evaluator() const { return Evaluator(symbols_); }
  Terms &terms() { return terms_; }

  // That each symbol is its number.
  std::vector<TermRef> Facts() {
    std::vector<TermRef> facts;
    for (const auto &[name, value] : symbols_) {
      int width = widths_.contains(name) ? widths_.at(name) : 64;
      facts.push_back(terms_.Equal(terms_.Symbol(width, name),
                                   terms_.Constant(width, value)));
    }
    return facts;
  }

 private:
  uint64_t Pick(uint64_t count) { return random_() % count; }

  void Add(TermRef term, uint64_t value) { all_.emplace_back(term, value); }

  void AddSymbol(int width, uint64_t value) {
    std::string name = absl::StrCat("s", symbols_.size());
    symbols_[name] = Bits(value, width);
    widths_[name] = width;
    Add(terms_.Symbol(width, name), Bits(value, width));
  }

  // One of the last ones, more often than an old one.
  std::pair<TermRef, uint64_t> Any(int width) {
    while (true) {
      size_t recent = std::min<size_t>(all_.size(), 40);
      size_t i =
          Pick(2) == 0 ? Pick(all_.size()) : all_.size() - 1 - Pick(recent);
      if (all_[i].first->width == width) return all_[i];
    }
  }

  // An address in the area for `size` bytes: a constant from the begin, or a
  // term with the same number.
  std::pair<TermRef, uint64_t> Address(uint64_t size) {
    uint64_t at = Pick(kArea - size + 1);
    if (Pick(3) != 0) return {terms_.AddConstant(begin_, at), at};
    TermRef any = terms_.ZeroExtend(Any(8).first, 64);
    uint64_t value = evaluator().Number(any);
    return {terms_.AddConstant(terms_.Add(begin_, any), at - value), at};
  }

  void Remember(TermRef a, uint64_t x) {
    if (a->width < kByte) return;
    auto size = static_cast<uint64_t>(a->width / kByte);
    auto [address, at] = Address(size);
    if (Pick(4) == 0) {
      // Copies, from where the two do not meet.
      uint64_t length = 1 + Pick(4);
      uint64_t from = Pick(kArea / 2 - length + 1);
      uint64_t to = kArea / 2 + Pick(kArea / 2 - length + 1);
      memory_ = terms_.Copy(memory_, terms_.AddConstant(begin_, to), memory_,
                            terms_.AddConstant(begin_, from),
                            terms_.Constant(64, length));
      for (uint64_t i = 0; i < length; ++i) area_[to + i] = area_[from + i];
      return;
    }
    memory_ = terms_.Store(memory_, address, a);
    for (uint64_t i = 0; i < size; ++i) {
      area_[at + i] = static_cast<uint8_t>(x >> (i * kByte));
    }
  }

  void Recall(int width) {
    if (width < kByte) return;
    auto size = static_cast<uint64_t>(width / kByte);
    auto [address, at] = Address(size);
    uint64_t number = 0;
    for (uint64_t i = size; i-- > 0;) {
      number = number << kByte | area_[at + i];
    }
    Add(terms_.Load(memory_, address, width), number);
  }

  std::mt19937_64 random_;
  Terms terms_;
  std::vector<std::pair<TermRef, uint64_t>> all_;
  std::map<std::string, uint64_t> symbols_;
  std::map<std::string, int> widths_;
  TermRef begin_ = terms_.Bool(false);
  TermRef memory_ = begin_;
  Area area_ = {};
};

constexpr int kSteps = 60;

TEST(TermTest, ASimplerTermIsTheSameNumber) {
  constexpr uint64_t kSeeds = 3000;
  for (uint64_t seed = 0; seed < kSeeds; ++seed) {
    RandomTerms random(seed);
    for (int i = 0; i < kSteps; ++i) random.Step();
    Evaluator evaluator = random.evaluator();
    std::vector<TermRef> facts = random.Facts();
    for (const auto &[term, value] : random.all()) {
      ASSERT_EQ(evaluator.Number(term), value)
          << "seed " << seed << ": " << Text(term, 20);
      ASSERT_EQ(evaluator.Number(random.terms().Replace(facts, term)), value)
          << "seed " << seed << ": " << Text(term, 20);
    }
  }
}

TEST(TermTest, Z3FindsTheSameNumbers) {
  constexpr uint64_t kSeeds = 40;
  Solver solver(Z3_PATH);
  for (uint64_t seed = 0; seed < kSeeds; ++seed) {
    RandomTerms random(seed);
    for (int i = 0; i < kSteps; ++i) random.Step();
    TermRef all = random.terms().Bool(true);
    for (const auto &[term, value] : random.all()) {
      all = random.terms().Both(
          all, random.terms().Equal(
                   term, random.terms().Constant(term->width, value)));
    }
    std::vector<TermRef> facts = random.Facts();
    ASSERT_OK_AND_ASSIGN(Answer holds,
                         solver.Ask(Question(facts, all, {}), Effort::kLong));
    EXPECT_EQ(holds, Answer::kHolds) << "seed " << seed;
    // And no contradiction shows it.
    ASSERT_OK_AND_ASSIGN(
        Answer never,
        solver.Ask(Question(facts, random.terms().Bool(false), {}),
                   Effort::kLong));
    EXPECT_EQ(never, Answer::kFails) << "seed " << seed;
  }
}

// What the random terms above seldom have.
class FormsTest : public testing::Test {
 protected:
  Terms terms_;
  TermRef x_ = terms_.Symbol(32, "x");
  TermRef y_ = terms_.Symbol(32, "y");
  TermRef memory_ = terms_.AnyMemory("memory");
  TermRef at_ = terms_.Symbol(64, "at");

  TermRef Number(uint64_t value) { return terms_.Constant(32, value); }
};

TEST_F(FormsTest, ADivisionByZeroIsLeft) {
  for (Op op : {Op::kUnsignedDivide, Op::kUnsignedRemainder, Op::kSignedDivide,
                Op::kSignedRemainder}) {
    EXPECT_EQ(terms_.Binary(op, Number(5), Number(0))->op, op);
  }
}

TEST_F(FormsTest, WhatIsAsWideIsNotWidened) {
  TermRef x = terms_.Symbol(32, "x");
  EXPECT_EQ(terms_.SignExtend(x, 32), x);
  EXPECT_EQ(terms_.ZeroExtend(x, 32), x);
}

TEST_F(FormsTest, OneBitIsTrueOrFalse) {
  EXPECT_TRUE(IsTrue(terms_.Bool(true)));
  EXPECT_FALSE(IsTrue(terms_.Bool(false)));
  EXPECT_FALSE(IsTrue(Number(1)));
  EXPECT_FALSE(IsTrue(x_));
  EXPECT_TRUE(IsFalse(terms_.Bool(false)));
  EXPECT_FALSE(IsFalse(terms_.Bool(true)));
  EXPECT_FALSE(IsFalse(Number(0)));
  EXPECT_FALSE(IsFalse(x_));
}

TEST_F(FormsTest, AMaskOfTwoTermsKeepsBoth) {
  TermRef both = terms_.Binary(Op::kAnd, x_, y_);
  TermRef masked = terms_.Binary(Op::kAnd, both, Number(5));
  EXPECT_EQ(masked->arguments[0], both);
}

TEST_F(FormsTest, WhatIsMinusMoreThanABitIsNoMask) {
  TermRef byte = terms_.ZeroExtend(terms_.Symbol(8, "byte"), 32);
  TermRef minus = terms_.Subtract(Number(0), byte);
  EXPECT_EQ(terms_.Binary(Op::kAnd, x_, minus)->op, Op::kAnd);
}

TEST_F(FormsTest, AProductIsANumberOnlyIfItsFactorDividesIt) {
  TermRef half = terms_.Symbol(16, "half");
  TermRef wide = terms_.ZeroExtend(half, 32);
  auto times = [&](uint64_t factor, uint64_t number) {
    return terms_.Equal(terms_.Multiply(wide, Number(factor)), Number(number));
  };
  EXPECT_TRUE(IsFalse(times(8, 12)));
  EXPECT_EQ(times(8, 16), terms_.Equal(half, terms_.Constant(16, 2)));
  // It may wrap.
  EXPECT_EQ(times(1U << 17, 12)->arguments[0]->op, Op::kLinear);
}

TEST_F(FormsTest, AnotherNumberIsPutOnlyForWhatIsLoaded) {
  TermRef loaded = terms_.Load(memory_, at_, 32);
  TermRef other = terms_.Load(memory_, terms_.AddConstant(at_, 4), 32);
  std::array first = {terms_.Equal(loaded, x_)};
  EXPECT_EQ(terms_.Replace(first, loaded), x_);
  // Whichever was made first.
  Terms later;
  TermRef later_loaded =
      later.Load(later.AnyMemory("memory"), later.Symbol(64, "at"), 32);
  TermRef later_x = later.Symbol(32, "x");
  std::array second = {later.Equal(later_loaded, later_x)};
  EXPECT_EQ(later.Replace(second, later_loaded), later_x);
  std::array of_two = {terms_.Equal(loaded, other)};
  EXPECT_EQ(terms_.Replace(of_two, loaded), other);
  std::array of_none = {terms_.Equal(x_, y_),
                        terms_.Less(Op::kUnsignedLess, x_, y_)};
  EXPECT_EQ(terms_.Replace(of_none, x_), x_);
}

TEST_F(FormsTest, AnotherNumberIsPutInEachPart) {
  TermRef byte = terms_.Load(memory_, at_, 8);
  TermRef word = terms_.Load(memory_, terms_.AddConstant(at_, 8), 32);
  std::array facts = {terms_.Equal(byte, terms_.Constant(8, 0xff)),
                      terms_.Equal(word, Number(0x1234))};
  EXPECT_EQ(terms_.Replace(facts, terms_.SignExtend(byte, 32)),
            Number(0xffffffff));
  EXPECT_EQ(terms_.Replace(facts, terms_.Extract(word, 8, 8)),
            terms_.Constant(8, 0x12));
}

TEST_F(FormsTest, WhereTheRestFailsNothingIsSaidOfOtherForms) {
  TermRef wide = terms_.Binary(Op::kOr, x_, y_);
  EXPECT_EQ(terms_.WhereTheRestFails(wide), wide);
  EXPECT_EQ(terms_.WhereTheRestFails(terms_.Bool(true)), terms_.Bool(true));
  TermRef bit = terms_.Symbol(1, "bit");
  TermRef flag = terms_.Symbol(1, "flag");
  // Neither says that a number has a value.
  for (TermRef part : {terms_.Not(flag), terms_.Not(terms_.Equal(x_, y_)),
                       terms_.Binary(Op::kXor, bit, flag)}) {
    TermRef either = terms_.Either(part, bit);
    EXPECT_EQ(terms_.WhereTheRestFails(either), either);
  }
}

TEST_F(FormsTest, ANumberDoesNotHaveTwoValues) {
  TermRef is_one = terms_.Equal(x_, Number(1));
  TermRef is_two = terms_.Equal(x_, Number(2));
  TermRef bit = terms_.Symbol(1, "bit");
  EXPECT_TRUE(IsTrue(terms_.WhereTheRestFails(
      terms_.Either(terms_.Not(is_one), terms_.Not(is_two)))));
  // The same value twice is one.
  TermRef twice = terms_.Either(
      terms_.Either(terms_.Not(is_one), bit),
      terms_.Either(terms_.Not(is_one), terms_.Symbol(1, "flag")));
  EXPECT_FALSE(IsTrue(terms_.WhereTheRestFails(twice)));
}

TEST_F(FormsTest, AMemoryIsReadThroughOnlyWhereItsSizeIsKnown) {
  TermRef byte = terms_.Symbol(8, "byte");
  TermRef size = terms_.Symbol(64, "size");
  TermRef filled = terms_.Fill(memory_, at_, size, byte);
  EXPECT_EQ(terms_.Load(filled, at_, 8)->op, Op::kLoad);
  TermRef four = terms_.Constant(64, 4);
  filled = terms_.Fill(memory_, at_, four, byte);
  EXPECT_EQ(terms_.Load(filled, at_, 32)->op, Op::kLoad);
  EXPECT_EQ(terms_.Fill(memory_, at_, terms_.Constant(64, 0), byte), memory_);
}

TEST_F(FormsTest, TextNamesEachOperation) {
  TermRef bit = terms_.Symbol(1, "bit");
  TermRef byte = terms_.Symbol(8, "byte");
  TermRef size = terms_.Symbol(64, "size");
  EXPECT_EQ(Text(terms_.Choose(bit, x_, y_)), "ite32(bit, x, y)");
  EXPECT_EQ(Text(terms_.SignExtend(byte, 32)), "sext32(byte)");
  EXPECT_EQ(Text(terms_.Extract(x_, 8, 8)), "bits8(x)");
  EXPECT_EQ(Text(terms_.Load(terms_.Table(3), size, 8)), "load8(table3, size)");
  EXPECT_EQ(Text(terms_.Store(memory_, at_, byte)), "store0(memory, at, byte)");
  EXPECT_EQ(Text(terms_.Fill(memory_, at_, size, byte)),
            "fill0(memory, at, size, byte)");
  EXPECT_EQ(Text(terms_.Copy(memory_, at_, memory_, size, size)),
            "copy0(memory, at, memory, size, size)");
}

TEST_F(FormsTest, ASymbolIsDeclaredOnce) {
  std::array once = {x_};
  std::array twice = {x_, x_};
  EXPECT_EQ(Question({}, terms_.Equal(x_, y_), {}, twice),
            Question({}, terms_.Equal(x_, y_), {}, once));
}

class SizesTest : public testing::Test {
 protected:
  // That `x` is no more than `most`.
  std::vector<TermRef> AtMost(uint64_t most) {
    return {terms_.Not(
        terms_.Less(Op::kUnsignedLess, terms_.Constant(64, most), x_))};
  }
  // That what `more` adds to `x` makes it no less.
  TermRef IsNoLess(TermRef more) {
    return terms_.Not(terms_.Less(Op::kUnsignedLess, more, x_));
  }

  Terms terms_;
  TermRef x_ = terms_.Symbol(64, "x");
  TermRef half_ = terms_.Binary(Op::kShiftRight, x_, terms_.Constant(64, 1));
};

TEST_F(SizesTest, ASumThatFitsIsNoLessThanItsPart) {
  TermRef sum = terms_.AddConstant(terms_.Add(x_, half_), 5);
  EXPECT_TRUE(
      FollowsFromSizes(terms_, AtMost(uint64_t{1} << 62), IsNoLess(sum)));
}

TEST_F(SizesTest, ASumThatFitsIsMoreThanItsPart) {
  TermRef less = terms_.Less(Op::kUnsignedLess, x_, terms_.AddConstant(x_, 3));
  EXPECT_TRUE(FollowsFromSizes(terms_, AtMost(9), less));
  EXPECT_FALSE(FollowsFromSizes(terms_, {}, less));
  // What is added is at least 1 only if it does not wrap.
  TermRef small = terms_.AddConstant(half_, 1);
  less = terms_.Less(Op::kUnsignedLess, x_, terms_.Add(x_, small));
  EXPECT_TRUE(FollowsFromSizes(terms_, AtMost(9), less));
  TermRef any = terms_.AddConstant(terms_.Symbol(64, "y"), 1);
  std::vector<TermRef> facts = AtMost(9);
  facts.push_back(terms_.Less(Op::kUnsignedLess, any, terms_.Constant(64, 9)));
  less = terms_.Less(Op::kUnsignedLess, x_, terms_.Add(x_, any));
  EXPECT_FALSE(FollowsFromSizes(terms_, facts, less));
}

TEST_F(SizesTest, WhetherTwoDifferIsNoSize) {
  TermRef differ =
      terms_.Binary(Op::kXor, terms_.Symbol(1, "a"), terms_.Symbol(1, "b"));
  EXPECT_FALSE(FollowsFromSizes(terms_, {}, differ));
  std::array facts = {differ};
  EXPECT_FALSE(FollowsFromSizes(
      terms_, facts,
      terms_.Not(terms_.Less(Op::kUnsignedLess, x_, terms_.Constant(64, 2)))));
}

TEST_F(SizesTest, ASumThatMayWrapSaysNothing) {
  TermRef sum = terms_.AddConstant(terms_.Add(x_, half_), 5);
  EXPECT_FALSE(FollowsFromSizes(terms_, {}, IsNoLess(sum)));
  EXPECT_FALSE(
      FollowsFromSizes(terms_, AtMost(uint64_t{3} << 62), IsNoLess(sum)));
}

TEST_F(SizesTest, ASumWithoutThePartSaysNothing) {
  TermRef sum = terms_.AddConstant(half_, 5);
  EXPECT_FALSE(FollowsFromSizes(terms_, AtMost(100), IsNoLess(sum)));
}

TEST_F(SizesTest, ASumWithLessOfThePartSaysNothing) {
  std::vector<TermRef> facts = AtMost(100);
  TermRef twice = terms_.Add(x_, x_);
  TermRef goal = terms_.Not(
      terms_.Less(Op::kUnsignedLess, terms_.AddConstant(x_, 1), twice));
  EXPECT_FALSE(FollowsFromSizes(terms_, facts, goal));
}

TEST_F(SizesTest, ASumOfFewBitsIsLessThanANumber) {
  TermRef sum = terms_.Add(half_, terms_.Constant(64, 1));
  auto is_less = [&](Op op, uint64_t than) {
    return FollowsFromSizes(terms_, AtMost(10),
                            terms_.Less(op, sum, terms_.Constant(64, than)));
  };
  EXPECT_TRUE(is_less(Op::kUnsignedLess, 7));
  EXPECT_TRUE(is_less(Op::kSignedLess, 7));
  EXPECT_FALSE(is_less(Op::kUnsignedLess, 6));
  EXPECT_FALSE(is_less(Op::kSignedLess, 6));
  // Less than no number with a sign.
  EXPECT_FALSE(is_less(Op::kSignedLess, ~uint64_t{0}));
}

// Two arrays of 20 bytes, `y` how far one is from the other.
TEST_F(SizesTest, WhatIsInOneArrayIsNotInTheOther) {
  TermRef y = terms_.Symbol(64, "y");
  auto is_at_least = [&](TermRef number, uint64_t least) {
    return terms_.Not(
        terms_.Less(Op::kUnsignedLess, number, terms_.Constant(64, least)));
  };
  TermRef other_way = terms_.Subtract(terms_.Constant(64, 0), y);
  std::vector<TermRef> facts = AtMost(9);
  facts.push_back(is_at_least(y, 20));
  TermRef twice = terms_.Add(x_, x_);
  TermRef after = terms_.Add(y, twice);
  TermRef before = terms_.Subtract(y, twice);
  EXPECT_TRUE(FollowsFromSizes(terms_, facts, is_at_least(before, 2)));
  EXPECT_FALSE(FollowsFromSizes(terms_, facts, is_at_least(before, 3)));
  // It may wrap.
  EXPECT_FALSE(FollowsFromSizes(terms_, facts, is_at_least(after, 2)));
  facts.push_back(is_at_least(other_way, 19));
  EXPECT_TRUE(FollowsFromSizes(terms_, facts, is_at_least(after, 2)));
  facts.back() = is_at_least(other_way, 18);
  EXPECT_FALSE(FollowsFromSizes(terms_, facts, is_at_least(after, 2)));
}

TEST_F(SizesTest, WhatIsChosenWhereItIsSmallIsSmall) {
  TermRef limit = terms_.Constant(64, 10);
  TermRef small = terms_.Choose(terms_.Less(Op::kUnsignedLess, x_, limit), x_,
                                terms_.Constant(64, 3));
  EXPECT_EQ(Most({}, small), 9);
  // The same with a mask.
  TermRef is_small = terms_.Less(Op::kUnsignedLess, x_, limit);
  TermRef mask =
      terms_.Subtract(terms_.Constant(64, 0), terms_.ZeroExtend(is_small, 64));
  EXPECT_EQ(Most({}, terms_.Binary(Op::kAnd, x_, mask)), 9);
}

TEST_F(SizesTest, ANumberWithoutASignBitIsNoLargerWhenItIsWidened) {
  TermRef byte = terms_.Symbol(8, "byte");
  TermRef wide = terms_.SignExtend(byte, 64);
  EXPECT_EQ(Most({}, wide), ~uint64_t{0});
  std::array facts = {
      terms_.Less(Op::kUnsignedLess, byte, terms_.Constant(8, 100))};
  EXPECT_EQ(Most(facts, wide), 99);
}

TEST_F(SizesTest, AShiftByAnUnknownNumberSaysNothing) {
  TermRef y = terms_.Symbol(64, "y");
  std::vector<TermRef> facts = AtMost(100);
  EXPECT_EQ(Most(facts, terms_.Binary(Op::kShiftRight, x_, y)), ~uint64_t{0});
  EXPECT_EQ(
      Most(facts, terms_.Binary(Op::kShiftRight, x_, terms_.Constant(64, 64))),
      ~uint64_t{0});
}

TEST_F(SizesTest, OnlyAComparisonWithANumberLimits) {
  TermRef y = terms_.Symbol(64, "y");
  TermRef byte = terms_.Symbol(8, "byte");
  TermRef wide = terms_.ZeroExtend(byte, 32);
  auto limit = [&](uint64_t number) { return terms_.Constant(32, number); };
  std::array nothing = {
      terms_.Equal(x_, y),
      terms_.Not(terms_.Equal(x_, y)),
      terms_.Binary(Op::kXor, terms_.Symbol(1, "a"), terms_.Symbol(1, "b")),
      terms_.Less(Op::kUnsignedLess, x_, y),
      terms_.Less(Op::kSignedLess, x_, terms_.Constant(64, 5)),
      // This cannot be, so nothing has to follow.
      terms_.Less(Op::kSignedLess, wide, limit(0)),
      // Each number is less than -5 without a sign.
      terms_.Not(terms_.Less(Op::kSignedLess, limit(0xfffffffb), wide)),
  };
  EXPECT_EQ(Most(nothing, x_), ~uint64_t{0});
  EXPECT_EQ(Most(nothing, byte), 0xff);
  std::array signed_limit = {terms_.Less(Op::kSignedLess, wide, limit(5))};
  EXPECT_EQ(Most(signed_limit, byte), 4);
}

TEST_F(SizesTest, WhatHasAWiderFormIsComparedAsItIs) {
  TermRef byte = terms_.Symbol(8, "byte");
  TermRef half = terms_.Symbol(16, "half");
  std::array facts = {
      terms_.Less(Op::kUnsignedLess, byte, terms_.Constant(8, 10)),
      terms_.Not(
          terms_.Less(Op::kUnsignedLess, half, terms_.Constant(16, 10)))};
  TermRef less = terms_.Less(Op::kUnsignedLess, terms_.ZeroExtend(byte, 32),
                             terms_.ZeroExtend(half, 32));
  EXPECT_FALSE(FollowsFromSizes(terms_, {}, less));
  EXPECT_FALSE(FollowsFromSizes(terms_, facts, x_));
  EXPECT_TRUE(FollowsFromSizes(
      terms_, facts,
      terms_.Not(terms_.Less(Op::kUnsignedLess, terms_.Constant(32, 256),
                             terms_.ZeroExtend(byte, 32)))));
}

TEST_F(SizesTest, HowFarNumbersAreIsOnlyKnownOfSmallParts) {
  TermRef y = terms_.Symbol(64, "y");
  auto is_at_least = [&](TermRef number, uint64_t least) {
    return terms_.Not(
        terms_.Less(Op::kUnsignedLess, number, terms_.Constant(64, least)));
  };
  TermRef goal = is_at_least(terms_.Subtract(y, x_), 2);
  // x may be anything.
  std::array far = {is_at_least(y, 20)};
  EXPECT_FALSE(FollowsFromSizes(terms_, far, goal));
  std::vector<TermRef> facts = AtMost(9);
  facts.push_back(is_at_least(y, 20));
  EXPECT_TRUE(FollowsFromSizes(terms_, facts, goal));
  // Too large a factor to say anything.
  TermRef many = terms_.Multiply(x_, terms_.Constant(64, uint64_t{1} << 40));
  EXPECT_FALSE(FollowsFromSizes(terms_, facts,
                                is_at_least(terms_.Subtract(y, many), 2)));
  // The difference is no sum.
  TermRef masked = terms_.Binary(Op::kAnd, x_, y);
  EXPECT_FALSE(
      FollowsFromSizes(terms_, far, is_at_least(terms_.Add(y, masked), 2)));
  // Facts of other forms and widths.
  std::array others = {
      terms_.Not(terms_.Less(Op::kSignedLess, y, terms_.Constant(64, 20))),
      terms_.Not(terms_.Less(Op::kUnsignedLess, y, x_)),
      terms_.Not(terms_.Less(Op::kUnsignedLess, terms_.Symbol(8, "byte"),
                             terms_.Constant(8, 20)))};
  EXPECT_FALSE(FollowsFromSizes(terms_, others, goal));
}

class ValuesTest : public testing::Test {
 protected:
  // 1 if x has the value.
  TermRef Is(uint64_t value) {
    return terms_.ZeroExtend(terms_.Equal(x_, terms_.Constant(16, value)), 32);
  }

  Terms terms_;
  TermRef x_ = terms_.Symbol(16, "x");
};

TEST_F(ValuesTest, ASumOfWhichValueItIsIsOneBit) {
  TermRef sum = terms_.Add(terms_.Add(Is(1), Is(5)), Is(3));
  EXPECT_EQ(sum->op, Op::kZeroExtend);
  EXPECT_EQ(sum, terms_.Add(terms_.Add(Is(3), Is(1)), Is(5)));
  EXPECT_EQ(terms_.Subtract(sum, Is(3)), terms_.Add(Is(1), Is(5)));
  EXPECT_EQ(terms_.Subtract(sum, sum), terms_.Constant(32, 0));
}

TEST_F(ValuesTest, WhatIsTwiceInASumCountsTwice) {
  TermRef sum = terms_.Add(terms_.Add(Is(1), Is(5)), Is(5));
  EXPECT_EQ(terms_.Subtract(sum, terms_.Add(Is(5), Is(5))), Is(1));
}

TEST_F(ValuesTest, TheValuesOfTwoNumbersAreNotJoined) {
  TermRef y = terms_.Symbol(16, "y");
  TermRef either = terms_.Either(terms_.Equal(x_, terms_.Constant(16, 1)),
                                 terms_.Equal(y, terms_.Constant(16, 2)));
  TermRef sum = terms_.Add(terms_.ZeroExtend(either, 32), Is(3));
  EXPECT_EQ(sum->op, Op::kLinear);
}

TEST_F(ValuesTest, WhereTheRestFailsANumberHasItsValue) {
  TermRef is_five = terms_.Equal(x_, terms_.Constant(16, 5));
  TermRef y = terms_.Symbol(1, "y");
  EXPECT_TRUE(IsTrue(
      terms_.WhereTheRestFails(terms_.Either(terms_.Not(is_five), is_five))));
  TermRef is_six = terms_.Equal(x_, terms_.Constant(16, 6));
  EXPECT_EQ(terms_.WhereTheRestFails(
                terms_.Either(terms_.Not(is_five), terms_.Either(is_six, y))),
            terms_.Either(terms_.Not(is_five), y));
  // Nothing says that x is five here.
  TermRef either = terms_.Either(is_five, y);
  EXPECT_EQ(terms_.WhereTheRestFails(either), either);
}

TEST(SolverTest, WhatIsUnknownMayBeAnything) {
  Terms terms;
  TermRef x = terms.Symbol(64, "x");
  TermRef sum = terms.AddConstant(x, 1);
  TermRef fact = terms.Less(Op::kUnsignedLess, sum, terms.Constant(64, 5));
  TermRef weaker = terms.Less(Op::kUnsignedLess, sum, terms.Constant(64, 6));
  TermRef about_x = terms.Not(terms.Equal(x, terms.Constant(64, 9)));
  std::vector<TermRef> facts = {fact};
  std::vector<TermRef> unknown = {sum};
  Solver solver(Z3_PATH);
  ASSERT_OK_AND_ASSIGN(
      Answer holds,
      solver.Ask(Question(facts, weaker, {}, unknown), Effort::kShort));
  EXPECT_EQ(holds, Answer::kHolds);
  ASSERT_OK_AND_ASSIGN(
      Answer lost,
      solver.Ask(Question(facts, about_x, {}, unknown), Effort::kShort));
  EXPECT_EQ(lost, Answer::kFails);
}

TEST(SolverTest, WhatIsTooHardIsUnknown) {
  // That the largest prime below 2^62 has no two factors.
  Terms terms;
  TermRef a = terms.Symbol(64, "a");
  TermRef b = terms.Symbol(64, "b");
  auto is_small = [&](TermRef factor) {
    return terms.Both(
        terms.Less(Op::kUnsignedLess, terms.Constant(64, 1), factor),
        terms.Less(Op::kUnsignedLess, factor,
                   terms.Constant(64, uint64_t{1} << 32)));
  };
  std::vector<TermRef> facts = {is_small(a), is_small(b)};
  TermRef goal = terms.Not(terms.Equal(
      terms.Multiply(a, b), terms.Constant(64, 4611686018427387847U)));
  Solver solver(Z3_PATH);
  ASSERT_OK_AND_ASSIGN(Answer answer,
                       solver.Ask(Question(facts, goal, {}), Effort::kShort));
  EXPECT_EQ(answer, Answer::kUnknown);
}

TEST(SolverTest, WhatIsNoQuestionIsAnError) {
  Solver solver(Z3_PATH);
  EXPECT_THAT(solver.Ask("(nonsense)", Effort::kShort).status().message(),
              HasSubstr("Z3 says"));
}

}  // namespace
}  // namespace bedrock::equivalence
