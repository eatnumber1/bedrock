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
#include <optional>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/base/attributes.h"
#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/numeric/int128.h"
#include "absl/status/status_matchers.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "bedrock/equivalence/solver.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOkAndHolds;
using ::testing::HasSubstr;
using ::testing::Not;
using ::testing::Optional;

// source: the widths of C's char, short, int and long on x86-64.
constexpr int kByte = 8;
constexpr int kShort = 16;
constexpr int kInt = 32;
constexpr int kAddress = 64;
constexpr int kWide = 128;
constexpr std::array kWidths = {1, kByte, kShort, kInt, kAddress};
constexpr uint64_t kIntBytes = kInt / kByte;
// chosen: numbers that differ, and whose order matters in some tests.
constexpr uint64_t kLess = 3;
constexpr uint64_t kFew = 5;
constexpr uint64_t kMostX = 9;
constexpr uint64_t kLimit = 10;
constexpr uint64_t kFar = 20;
constexpr uint64_t kMuch = 100;
// chosen: enough of a term to see what it is.
constexpr int kDeep = 20;
constexpr uint64_t kArea = 32;
constexpr uint64_t kAreaBegin = 0x7000;

// The bytes at kAreaBegin.
using Area = std::array<uint8_t, kArea>;

uint64_t Reference(Op op, int width, uint64_t a, uint64_t b) {
  auto signed_a = SignedBits(a, width);
  auto signed_b = SignedBits(b, width);
  bool is_long = std::cmp_greater_equal(b, width);
  switch (op) {
    case Op::kMultiply:
      return Bits(a * b, width);
    case Op::kUnsignedDivide:
      return a / b;
    case Op::kUnsignedRemainder:
      return a % b;
    case Op::kSignedDivide:
      return Bits(static_cast<uint64_t>(signed_a / signed_b), width);
    case Op::kSignedRemainder:
      return Bits(static_cast<uint64_t>(signed_a % signed_b), width);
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
      return Bits(
          static_cast<uint64_t>(signed_a >> (is_long ? kAddress - 1 : b)),
          width);
    case Op::kEqual:
      return a == b ? 1 : 0;
    case Op::kUnsignedLess:
      return a < b ? 1 : 0;
    case Op::kSignedLess:
      return signed_a < signed_b ? 1 : 0;
    case Op::kConstant:
    case Op::kSymbol:
    case Op::kLinear:
    case Op::kChoose:
    case Op::kZeroExtend:
    case Op::kSignExtend:
    case Op::kExtract:
    case Op::kLoad:
    case Op::kAnyMemory:
    case Op::kTable:
    case Op::kStore:
    case Op::kFill:
    case Op::kCopy:
    case Op::kConcat:
    case Op::kApply:
      ADD_FAILURE() << "no operation of two numbers";
      return 0;
  }
}

// The number that a term is, where each symbol has its number.
class Evaluator {
 public:
  explicit Evaluator(absl::btree_map<std::string, uint64_t> symbols)
      : symbols_(std::move(symbols)) {}

  // NOLINTBEGIN(misc-no-recursion): it goes as deep as terms are in terms.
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
      case Op::kConcat: {
        uint64_t number = 0;
        for (size_t i = term->arguments.size(); i-- > 0;) {
          number = number << term->arguments[i]->width | of(i);
        }
        return number;
      }
      case Op::kMultiply:
      case Op::kUnsignedDivide:
      case Op::kUnsignedRemainder:
      case Op::kSignedDivide:
      case Op::kSignedRemainder:
      case Op::kAnd:
      case Op::kOr:
      case Op::kXor:
      case Op::kShiftLeft:
      case Op::kShiftRight:
      case Op::kArithmeticShiftRight:
      case Op::kEqual:
      case Op::kUnsignedLess:
      case Op::kSignedLess:
      case Op::kAnyMemory:
      case Op::kTable:
      case Op::kStore:
      case Op::kFill:
      case Op::kCopy:
      case Op::kApply:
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
        if (std::cmp_greater_equal(distance, stored->width / kByte)) break;
        return Bits(Number(stored) >> (distance * kByte), kByte);
      }
      case Op::kFill:
        if (distance >= Number(memory->arguments[2])) break;
        return Number(memory->arguments[kFillNumber]);
      case Op::kCopy:
        if (distance >= Number(memory->arguments[kReadSize])) break;
        return Byte(memory->arguments[2],
                    Number(memory->arguments[kReadAddress]) + distance);
      case Op::kConstant:
      case Op::kSymbol:
      case Op::kLinear:
      case Op::kMultiply:
      case Op::kUnsignedDivide:
      case Op::kUnsignedRemainder:
      case Op::kSignedDivide:
      case Op::kSignedRemainder:
      case Op::kAnd:
      case Op::kOr:
      case Op::kXor:
      case Op::kShiftLeft:
      case Op::kShiftRight:
      case Op::kArithmeticShiftRight:
      case Op::kEqual:
      case Op::kUnsignedLess:
      case Op::kSignedLess:
      case Op::kChoose:
      case Op::kZeroExtend:
      case Op::kSignExtend:
      case Op::kExtract:
      case Op::kLoad:
      case Op::kAnyMemory:
      case Op::kTable:
      case Op::kConcat:
      case Op::kApply:
        ADD_FAILURE() << "no memory";
        return 0;
    }
    return Byte(memory->arguments[0], address);
  }
  // NOLINTEND(misc-no-recursion)

  absl::btree_map<std::string, uint64_t> symbols_;
};

// Terms, each with the number that it has to be.
class RandomTerms {
 public:
  explicit RandomTerms(uint64_t seed) : random_(seed) {
    for (int width : kWidths) {
      for (int i = 0; i < kSymbols; ++i) {
        AddSymbol(width, Pick(kSeldom) == 0 ? kLess : random_());
      }
      for (uint64_t value : {uint64_t{0}, uint64_t{1}, ~uint64_t{0}}) {
        Add(terms_.Constant(width, value), Bits(value, width));
      }
      auto half = static_cast<uint64_t>(width / 2);
      Add(terms_.Constant(width, half), Bits(half, width));
    }
    symbols_["begin"] = kAreaBegin;
    area_.fill(kFilled);
  }

  void Step() {
    int width = kWidths[Pick(kWidths.size())];
    auto [a, x] = Any(width);
    auto [b, y] = Any(width);
    switch (static_cast<Kind>(Pick(kKinds))) {
      case Kind::kAdd:
        Add(terms_.Add(a, b), Bits(x + y, width));
        return;
      case Kind::kSubtract:
        Add(terms_.Subtract(a, b), Bits(x - y, width));
        return;
      case Kind::kLess: {
        constexpr std::array kCompares = {Op::kUnsignedLess, Op::kSignedLess};
        Op op = kCompares[Pick(2)];
        Add(terms_.Less(op, a, b), Reference(op, width, x, y));
        return;
      }
      case Kind::kEqual:
        Add(terms_.Equal(a, b), x == y ? 1 : 0);
        return;
      case Kind::kChoose: {
        auto [condition, holds] = Any(1);
        Add(terms_.Choose(condition, a, b), holds != 0 ? x : y);
        return;
      }
      case Kind::kExtend: {
        int wide = kWidths[Pick(kWidths.size())];
        if (wide <= width) return;
        Add(terms_.ZeroExtend(a, wide), x);
        Add(terms_.SignExtend(a, wide),
            Bits(static_cast<uint64_t>(SignedBits(x, width)), wide));
        return;
      }
      case Kind::kExtract: {
        int narrow = kWidths[Pick(kWidths.size())];
        if (narrow >= width) return;
        int first =
            static_cast<int>(Pick(static_cast<uint64_t>(width - narrow) + 1));
        Add(terms_.Extract(a, first, narrow), Bits(x >> first, narrow));
        return;
      }
      case Kind::kRemember:
        Remember(a, x);
        return;
      case Kind::kRecall:
        Recall(width);
        return;
      case Kind::kBinary:
        Operate({a, x}, {b, y});
        return;
      case Kind::kJoin:
        Join({a, x}, {b, y});
        return;
      case Kind::kWide:
        Wide();
        return;
    }
  }

  const std::vector<std::pair<TermRef, uint64_t>> &all() const
      ABSL_ATTRIBUTE_LIFETIME_BOUND {
    return all_;
  }
  Evaluator evaluator() const { return Evaluator(symbols_); }
  Terms &terms() ABSL_ATTRIBUTE_LIFETIME_BOUND { return terms_; }

  // That each symbol is its number.
  std::vector<TermRef> Facts() {
    std::vector<TermRef> facts;
    for (const auto &[name, value] : symbols_) {
      int width = widths_.contains(name) ? widths_.at(name) : kAddress;
      facts.push_back(terms_.Equal(terms_.Symbol(width, name),
                                   terms_.Constant(width, value)));
    }
    return facts;
  }

 private:
  enum class Kind : uint8_t {
    kAdd,
    kSubtract,
    kLess,
    kEqual,
    kChoose,
    kExtend,
    kExtract,
    kRemember,
    kRecall,
    kBinary,
    kJoin,
    kWide,
  };
  static constexpr uint64_t kKinds =
      uint64_t{1} + static_cast<uint8_t>(Kind::kWide);
  // chosen: so that the steps have terms of each kind, and some twice.
  static constexpr int kSymbols = 3;
  static constexpr uint64_t kSeldom = 4;
  static constexpr size_t kRecent = 40;
  static constexpr uint8_t kFilled = 7;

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
      size_t recent = std::min(all_.size(), kRecent);
      size_t i =
          Pick(2) == 0 ? Pick(all_.size()) : all_.size() - 1 - Pick(recent);
      if (all_[i].first->width == width) return all_[i];
    }
  }

  void Operate(std::pair<TermRef, uint64_t> left,
               std::pair<TermRef, uint64_t> right) {
    auto [a, x] = left;
    auto [b, y] = right;
    int width = a->width;
    constexpr std::array kOperations = {Op::kMultiply,
                                        Op::kAnd,
                                        Op::kOr,
                                        Op::kXor,
                                        Op::kShiftLeft,
                                        Op::kShiftRight,
                                        Op::kArithmeticShiftRight,
                                        Op::kUnsignedDivide,
                                        Op::kUnsignedRemainder,
                                        Op::kSignedDivide,
                                        Op::kSignedRemainder};
    Op op = kOperations[Pick(kOperations.size())];
    bool has_sign = op == Op::kSignedDivide || op == Op::kSignedRemainder;
    bool divides =
        has_sign || op == Op::kUnsignedDivide || op == Op::kUnsignedRemainder;
    if (divides && y == 0) return;
    // The least number by minus one is undefined.
    if (has_sign && SignedBits(y, width) == -1) return;
    Add(terms_.Binary(op, a, b), Reference(op, width, x, y));
  }

  void Join(std::pair<TermRef, uint64_t> low,
            std::pair<TermRef, uint64_t> high) {
    int width = low.first->width;
    if (width == 1 || width == kAddress) return;
    std::array parts = {low.first, high.first};
    Add(terms_.Concat(parts), high.second << width | low.second);
  }

  // A number of 128 bits, made in one of the ways there are.
  std::pair<TermRef, absl::uint128> AnyWide() {
    auto [a, x] = Any(kWidths[Pick(kWidths.size())]);
    if (Pick(2) == 0) return AnyOfParts();
    if (Pick(2) == 0) return {terms_.ZeroExtend(a, kWide), x};
    if (Pick(2) == 0) return {terms_.Constant(kWide, x), x};
    absl::int128 number = SignedBits(x, a->width);
    return {terms_.SignExtend(a, kWide), static_cast<absl::uint128>(number)};
  }

  // Not only of halves.
  std::pair<TermRef, absl::uint128> AnyOfParts() {
    std::vector<TermRef> parts;
    absl::uint128 number = 0;
    int at = 0;
    for (int width : {kInt, kAddress, kShort, kShort}) {
      auto [part, value] = Any(width);
      number |= absl::uint128(value) << at;
      at += width;
      parts.push_back(part);
    }
    return {terms_.Concat(parts), number};
  }

  // Of what is made of two of them, some bits.
  void Wide() {
    auto [a, x] = AnyWide();
    auto [b, y] = Pick(kSeldom) == 0 ? std::pair(a, x) : AnyWide();
    auto [condition, holds] = Any(1);
    TermRef made = terms_.Choose(condition, a, b);
    absl::uint128 number = holds != 0 ? x : y;
    switch (Pick(kSeldom)) {
      case 0:
        made = terms_.Binary(Op::kAnd, made, a);
        number &= x;
        break;
      case 1:
        made = terms_.Binary(Op::kOr, made, b);
        number |= y;
        break;
      case 2:
        made = terms_.Binary(Op::kXor, made, b);
        number ^= y;
        break;
      default:
        break;
    }
    Add(terms_.Equal(made, a), number == x ? 1 : 0);
    Add(terms_.Less(Op::kUnsignedLess, made, a), number < x ? 1 : 0);
    Add(terms_.Less(Op::kSignedLess, made, b),
        static_cast<absl::int128>(number) < static_cast<absl::int128>(y) ? 1
                                                                         : 0);
    int width = kWidths[Pick(kWidths.size())];
    int first =
        static_cast<int>(Pick(static_cast<uint64_t>(kWide - width) + 1));
    Add(terms_.Extract(made, first, width),
        Bits(absl::Uint128Low64(number >> first), width));
  }

  // An address in the area for `size` bytes: a constant from the begin, or a
  // term with the same number.
  std::pair<TermRef, uint64_t> Address(uint64_t size) {
    uint64_t at = Pick(kArea - size + 1);
    if (Pick(kSeldom) != 0) return {terms_.AddConstant(begin_, at), at};
    TermRef any = terms_.ZeroExtend(Any(kByte).first, kAddress);
    uint64_t value = evaluator().Number(any);
    return {terms_.AddConstant(terms_.Add(begin_, any), at - value), at};
  }

  void Remember(TermRef a, uint64_t x) {
    if (a->width < kByte) return;
    auto size = static_cast<uint64_t>(a->width / kByte);
    auto [address, at] = Address(size);
    if (Pick(kSeldom) == 0) {
      // Copies, from where the two do not meet.
      uint64_t length = 1 + Pick(kIntBytes);
      uint64_t from = Pick((kArea / 2) - length + 1);
      uint64_t to = (kArea / 2) + Pick((kArea / 2) - length + 1);
      memory_ = terms_.Copy(memory_, terms_.AddConstant(begin_, to), memory_,
                            terms_.AddConstant(begin_, from),
                            terms_.Constant(kAddress, length));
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
  absl::btree_map<std::string, uint64_t> symbols_;
  absl::btree_map<std::string, int> widths_;
  TermRef begin_ = terms_.Symbol(kAddress, "begin");
  TermRef memory_ = terms_.Fill(terms_.AnyMemory("memory"), begin_,
                                terms_.Constant(kAddress, kArea),
                                terms_.Constant(kByte, kFilled));
  Area area_ = {};
};

// chosen: a term is then made of up to dozens of others.
constexpr int kSteps = 60;

TEST(TermTest, ASimplerTermIsTheSameNumber) {
  // chosen: it takes a second or two.
  constexpr uint64_t kSeeds = 3000;
  for (uint64_t seed = 0; seed < kSeeds; ++seed) {
    RandomTerms random(seed);
    for (int i = 0; i < kSteps; ++i) random.Step();
    Evaluator evaluator = random.evaluator();
    std::vector<TermRef> facts = random.Facts();
    for (const auto &[term, value] : random.all()) {
      ASSERT_EQ(evaluator.Number(term), value)
          << "seed " << seed << ": " << Text(term, kDeep);
      ASSERT_EQ(evaluator.Number(random.terms().Replace(facts, term)), value)
          << "seed " << seed << ": " << Text(term, kDeep);
    }
  }
}

TEST(TermTest, Z3FindsTheSameNumbers) {
  // chosen: as above; the solver takes longer.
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

// Else what is asked of whole numbers could prove anything.
TEST(TermTest, WhatIsSoOfBitsIsNoContradictionOfSums) {
  // chosen: as above.
  constexpr uint64_t kSeeds = 200;
  Solver solver(Z3_PATH);
  for (uint64_t seed = 0; seed < kSeeds; ++seed) {
    RandomTerms random(seed);
    for (int i = 0; i < kSteps; ++i) random.Step();
    std::vector<TermRef> facts = random.Facts();
    for (const auto &[term, value] : random.all()) {
      facts.push_back(random.terms().Equal(
          term, random.terms().Constant(term->width, value)));
    }
    ASSERT_OK_AND_ASSIGN(
        Answer never,
        solver.Ask(QuestionOfSums(facts, random.terms().Bool(false)),
                   Effort::kLong));
    EXPECT_EQ(never, Answer::kFails) << "seed " << seed;
  }
}

// What the random terms above seldom have.
class FormsTest : public testing::Test {
 protected:
  Terms terms_;
  TermRef x_ = terms_.Symbol(kInt, "x");
  TermRef y_ = terms_.Symbol(kInt, "y");
  TermRef memory_ = terms_.AnyMemory("memory");
  TermRef at_ = terms_.Symbol(kAddress, "at");
  TermRef x_wide_ = terms_.Symbol(kAddress, "wide");

  TermRef Number(uint64_t value) ABSL_ATTRIBUTE_LIFETIME_BOUND {
    return terms_.Constant(kInt, value);
  }
};

TEST_F(FormsTest, WhatIsMadeOfTheSameIsTheSame) {
  auto of = [&](std::string_view name, TermRef a, int width = kInt) {
    return terms_.Apply(width, name, {a});
  };
  EXPECT_EQ(of("sqrt", x_), of("sqrt", x_));
  TermRef same = terms_.Equal(of("sqrt", x_), of("sqrt", y_));
  std::array equal = {terms_.Equal(x_, y_)};
  Solver solver(Z3_PATH);
  auto ask = [&](std::span<const TermRef> facts, TermRef goal) {
    return solver.Ask(Question(facts, goal, {}), Effort::kShort);
  };
  EXPECT_THAT(ask(equal, same), IsOkAndHolds(Answer::kHolds));
  // Nothing says that it is of others, nor that another is.
  EXPECT_THAT(ask({}, same), IsOkAndHolds(Answer::kFails));
  EXPECT_THAT(ask(equal, terms_.Not(terms_.Equal(of("sqrt", x_), x_))),
              IsOkAndHolds(Answer::kFails));
  EXPECT_THAT(ask(equal, terms_.Equal(of("sqrt", x_), of("sin", y_))),
              IsOkAndHolds(Answer::kFails));
  EXPECT_THAT(
      ask(equal, terms_.Equal(of("sqrt", x_, kShort),
                              terms_.Extract(of("sqrt", y_), 0, kShort))),
      IsOkAndHolds(Answer::kFails));
  // A number that is known is put into it, too.
  TermRef loaded = terms_.Load(memory_, at_, kInt);
  std::array known = {terms_.Equal(loaded, Number(kFew))};
  EXPECT_EQ(terms_.Replace(known, of("sqrt", loaded)),
            of("sqrt", Number(kFew)));
  EXPECT_THAT(Text(of("sqrt", x_), 2), HasSubstr("sqrt32(x"));
}

TEST_F(FormsTest, ADivisionByZeroIsLeft) {
  for (Op op : {Op::kUnsignedDivide, Op::kUnsignedRemainder, Op::kSignedDivide,
                Op::kSignedRemainder}) {
    EXPECT_EQ(terms_.Binary(op, Number(5), Number(0))->op, op);
  }
}

TEST_F(FormsTest, ADivisionWithSignsOfNumbersIsANumber) {
  uint64_t least = uint64_t{1} << (kInt - 1);
  for (Op op : {Op::kSignedDivide, Op::kSignedRemainder}) {
    EXPECT_EQ(terms_.Binary(op, Number(least), Number(~uint64_t{0}))->op, op);
  }
  EXPECT_EQ(terms_.Binary(Op::kSignedDivide, Number(0 - kFar), Number(kLess)),
            Number(0 - (kFar / kLess)));
  EXPECT_EQ(
      terms_.Binary(Op::kSignedRemainder, Number(0 - kFar), Number(kLess)),
      Number(0 - (kFar % kLess)));
  EXPECT_EQ(
      terms_.Binary(Op::kSignedDivide, Number(kFar), Number(~uint64_t{0})),
      Number(0 - kFar));
}

TEST_F(FormsTest, TwoHalvesAreOneNumber) {
  TermRef low = terms_.ZeroExtend(x_, kAddress);
  TermRef high = terms_.Binary(Op::kShiftLeft, terms_.ZeroExtend(y_, kAddress),
                               terms_.Constant(kAddress, kInt));
  std::array parts = {x_, y_};
  TermRef both = terms_.Concat(parts);
  EXPECT_EQ(terms_.Binary(Op::kOr, low, high), both);
  EXPECT_EQ(terms_.Binary(Op::kOr, high, low), both);
  EXPECT_EQ(terms_.Extract(terms_.Binary(Op::kShiftRight, both,
                                         terms_.Constant(kAddress, kInt)),
                           0, kInt),
            y_);
  // They would share a bit, or leave one between them.
  for (int by : {kInt - 1, kInt + 1}) {
    TermRef shifted =
        terms_.Binary(Op::kShiftLeft, terms_.ZeroExtend(y_, kAddress),
                      terms_.Constant(kAddress, static_cast<uint64_t>(by)));
    EXPECT_EQ(terms_.Binary(Op::kOr, low, shifted)->op, Op::kOr);
  }
}

TEST_F(FormsTest, OnlyNarrowNumbersAreOneSideBySide) {
  constexpr int kMoreThanHalf = 40;
  TermRef low = terms_.ZeroExtend(x_, kAddress);
  // Bits of it are lost where it is shifted.
  for (TermRef high :
       {x_wide_, terms_.ZeroExtend(terms_.Extract(x_wide_, 0, kMoreThanHalf),
                                   kAddress)}) {
    TermRef shifted =
        terms_.Binary(Op::kShiftLeft, high, terms_.Constant(kAddress, kInt));
    EXPECT_EQ(terms_.Binary(Op::kOr, low, shifted)->op, Op::kOr);
  }
}

TEST_F(FormsTest, WhatIsWrittenInHalvesIsReadWhole) {
  TermRef after = terms_.AddConstant(at_, kIntBytes);
  terms_.Derive(after, at_);
  TermRef low = terms_.Store(memory_, at_, x_);
  std::array parts = {x_, y_};
  EXPECT_EQ(terms_.Load(terms_.Store(low, after, y_), at_, kAddress),
            terms_.Concat(parts));
  EXPECT_EQ(terms_.Load(terms_.Store(terms_.Store(memory_, after, y_), at_, x_),
                        at_, kAddress),
            terms_.Concat(parts));
  // A width that has no halves of whole bytes is left.
  constexpr int kThreeBytes = 24;
  EXPECT_EQ(terms_
                .Load(terms_.Store(memory_, at_, terms_.Extract(x_, 0, kByte)),
                      at_, kThreeBytes)
                ->op,
            Op::kLoad);
}

TEST_F(FormsTest, WhatIsAsWideIsNotWidened) {
  TermRef x = terms_.Symbol(kInt, "x");
  EXPECT_EQ(terms_.SignExtend(x, kInt), x);
  EXPECT_EQ(terms_.ZeroExtend(x, kInt), x);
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
  TermRef masked = terms_.Binary(Op::kAnd, both, Number(kFew));
  EXPECT_EQ(masked->arguments[0], both);
  // Of two masks one is left.
  EXPECT_EQ(terms_.Binary(Op::kAnd, terms_.Binary(Op::kAnd, x_, Number(kLimit)),
                          Number(kShort | 2)),
            terms_.Binary(Op::kAnd, x_, Number(2)));
}

TEST_F(FormsTest, WhatIsMinusMoreThanABitIsNoMask) {
  TermRef byte = terms_.ZeroExtend(terms_.Symbol(kByte, "byte"), kInt);
  TermRef minus = terms_.Subtract(Number(0), byte);
  EXPECT_EQ(terms_.Binary(Op::kAnd, x_, minus)->op, Op::kAnd);
}

TEST_F(FormsTest, AProductIsANumberOnlyIfItsFactorDividesIt) {
  TermRef half = terms_.Symbol(kShort, "half");
  TermRef wide = terms_.ZeroExtend(half, kInt);
  auto times = [&](uint64_t factor, uint64_t number) {
    return terms_.Equal(terms_.Multiply(wide, Number(factor)), Number(number));
  };
  EXPECT_TRUE(IsFalse(times(8, 12)));
  EXPECT_EQ(times(8, 16), terms_.Equal(half, terms_.Constant(kShort, 2)));
  // It may wrap.
  EXPECT_EQ(times(1U << 17, 12)->arguments[0]->op, Op::kLinear);
}

TEST_F(FormsTest, AnotherNumberIsPutOnlyForWhatIsLoaded) {
  TermRef loaded = terms_.Load(memory_, at_, kInt);
  TermRef other =
      terms_.Load(memory_, terms_.AddConstant(at_, kIntBytes), kInt);
  std::array first = {terms_.Equal(loaded, x_)};
  EXPECT_EQ(terms_.Replace(first, loaded), x_);
  // Whichever was made first.
  Terms later;
  TermRef later_loaded =
      later.Load(later.AnyMemory("memory"), later.Symbol(kAddress, "at"), kInt);
  TermRef later_x = later.Symbol(kInt, "x");
  std::array second = {later.Equal(later_loaded, later_x)};
  EXPECT_EQ(later.Replace(second, later_loaded), later_x);
  std::array of_two = {terms_.Equal(loaded, other)};
  EXPECT_EQ(terms_.Replace(of_two, loaded), other);
  std::array of_none = {terms_.Equal(x_, y_),
                        terms_.Less(Op::kUnsignedLess, x_, y_)};
  EXPECT_EQ(terms_.Replace(of_none, x_), x_);
}

TEST_F(FormsTest, AnotherNumberIsPutInEachPart) {
  TermRef byte = terms_.Load(memory_, at_, kByte);
  TermRef word = terms_.Load(memory_, terms_.AddConstant(at_, kByte), kInt);
  constexpr uint64_t kWord = 0x1234;
  std::array facts = {terms_.Equal(byte, terms_.Constant(kByte, MostOf(kByte))),
                      terms_.Equal(word, Number(kWord))};
  EXPECT_EQ(terms_.Replace(facts, terms_.SignExtend(byte, kInt)),
            Number(0xffffffff));
  EXPECT_EQ(terms_.Replace(facts, terms_.Extract(word, 8, 8)),
            terms_.Constant(kByte, 0x12));
  std::array parts = {
      byte, terms_.Load(memory_, terms_.AddConstant(at_, kAddress), kByte)};
  std::array parts_after = {terms_.Constant(kByte, MostOf(kByte)), parts[1]};
  EXPECT_EQ(terms_.Replace(facts, terms_.Concat(parts)),
            terms_.Concat(parts_after));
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
  TermRef byte = terms_.Symbol(kByte, "byte");
  TermRef size = terms_.Symbol(kAddress, "size");
  TermRef filled = terms_.Fill(memory_, at_, size, byte);
  EXPECT_EQ(terms_.Load(filled, at_, kByte)->op, Op::kLoad);
  TermRef four = terms_.Constant(kAddress, kIntBytes);
  filled = terms_.Fill(memory_, at_, four, byte);
  EXPECT_EQ(terms_.Load(filled, at_, kInt)->op, Op::kLoad);
  EXPECT_EQ(terms_.Fill(memory_, at_, terms_.Constant(kAddress, 0), byte),
            memory_);
}

// Of what no byte of a variable can be: nothing says it to the solver but that
// variables are apart.
TEST_F(FormsTest, AVariableIsWhereNothingElseIs) {
  constexpr uint64_t kSize = 16;
  TermRef given = terms_.Symbol(kAddress, "given");
  terms_.Give(given);
  terms_.Give(memory_);
  TermRef v = terms_.Variable("v", {.size = kSize, .alignment = kIntBytes});
  TermRef w = terms_.Variable("w", {.size = kSize, .depth = 1});
  TermRef some = terms_.Symbol(kAddress, "some");
  TermRef in_v = terms_.Add(v, some);
  EXPECT_EQ(VariableOf(in_v), v);
  EXPECT_EQ(VariableOf(terms_.Subtract(v, w)), nullptr);
  EXPECT_EQ(VariableOf(terms_.Subtract(some, v)), nullptr);
  TermRef stored = terms_.Store(memory_, in_v, x_);
  auto passes = [&](TermRef address) {
    return terms_.Load(stored, address, kInt) ==
           terms_.Load(memory_, address, kInt);
  };
  EXPECT_TRUE(passes(given));
  EXPECT_TRUE(passes(w));
  EXPECT_FALSE(passes(v));
  EXPECT_FALSE(passes(some));
  // What was there at the entry has not the address of a variable.
  EXPECT_TRUE(passes(terms_.Load(memory_, given, kAddress)));
  TermRef holds_v = terms_.Store(memory_, given, v);
  EXPECT_FALSE(passes(terms_.Load(holds_v, some, kAddress)));
  // It may be any sum, unless it was made from an address.
  TermRef at_some = terms_.Add(given, some);
  EXPECT_FALSE(passes(at_some));
  terms_.Derive(at_some, given);
  EXPECT_TRUE(passes(at_some));
  terms_.Derive(at_some, some);
  EXPECT_FALSE(passes(at_some));
  // A variable of a deeper frame than all of what there was.
  terms_.Begin(0);
  TermRef later = terms_.Symbol(kAddress, "later");
  EXPECT_TRUE(terms_.IsElsewhere(some, w));
  EXPECT_FALSE(terms_.IsElsewhere(some, v));
  EXPECT_FALSE(terms_.IsElsewhere(later, w));
  EXPECT_FALSE(terms_.IsElsewhere(some, later));
  // Unless the program told where it is.
  terms_.Tell(std::array{w});
  EXPECT_FALSE(terms_.IsElsewhere(some, w));
}

// A store that may be to where the load is hides none of those below it.
TEST_F(FormsTest, ALoadHasNoWriteToAVariableThatItIsNotIn) {
  TermRef given = terms_.Symbol(kAddress, "given");
  TermRef unsure = terms_.Symbol(kAddress, "unsure");
  for (TermRef term : {given, unsure, memory_}) terms_.Give(term);
  TermRef v = terms_.Variable("v", {.size = kIntBytes});
  TermRef before = terms_.Store(memory_, given, v);
  TermRef four = terms_.Constant(kAddress, kIntBytes);
  for (TermRef in_v :
       {terms_.Store(before, v, x_), terms_.Copy(before, v, memory_, v, four),
        terms_.Fill(before, v, four, terms_.Constant(kByte, kFew))}) {
    TermRef after = terms_.Store(in_v, unsure, y_);
    EXPECT_EQ(terms_.Load(after, given, kInt),
              terms_.Load(terms_.Store(before, unsure, y_), given, kInt));
    // It may be in `v`: so says what it was read from.
    TermRef read = terms_.Load(before, unsure, kAddress);
    EXPECT_NE(terms_.Load(after, read, kInt),
              terms_.Load(terms_.Store(before, unsure, y_), read, kInt));
  }
}

// Each is made of a number and one that was there at the entry, or not.
TEST_F(FormsTest, WhatIsMadeOfAnAddressMayBeOne) {
  TermRef v = terms_.Variable("v", {.size = 1});
  TermRef w = terms_.Variable("w", {.size = 1});
  terms_.Give(memory_);
  terms_.Give(at_);
  TermRef few = terms_.Constant(kAddress, kFew);
  TermRef byte = terms_.Constant(kByte, kFew);
  TermRef other = terms_.AnyMemory("other");
  terms_.Give(x_wide_);
  auto load = [&](TermRef memory) {
    return terms_.Load(memory, x_wide_, kAddress);
  };
  auto is_elsewhere = [&](TermRef address) {
    // The second time from what it found at the first.
    bool first = terms_.IsElsewhere(address, v);
    EXPECT_EQ(terms_.IsElsewhere(address, v), first);
    return first;
  };
  TermRef twice = terms_.Add(at_, at_);
  terms_.Derive(twice, at_);
  EXPECT_TRUE(is_elsewhere(few));
  EXPECT_TRUE(terms_.IsElsewhere(v, few));
  EXPECT_FALSE(terms_.IsElsewhere(few, at_));
  EXPECT_TRUE(is_elsewhere(load(terms_.Table(0))));
  EXPECT_TRUE(is_elsewhere(load(terms_.Store(memory_, at_, w))));
  EXPECT_FALSE(is_elsewhere(load(terms_.Store(memory_, at_, v))));
  EXPECT_FALSE(is_elsewhere(load(other)));
  EXPECT_TRUE(is_elsewhere(load(terms_.Fill(memory_, at_, at_, byte))));
  EXPECT_TRUE(is_elsewhere(load(terms_.Copy(memory_, at_, memory_, at_, at_))));
  EXPECT_FALSE(is_elsewhere(load(terms_.Copy(memory_, at_, other, at_, at_))));
  EXPECT_FALSE(is_elsewhere(terms_.Apply(kAddress, "f", {at_})));
  // Nor is there an operation that leaves out what it is made of.
  for (Op op : {Op::kUnsignedDivide, Op::kUnsignedRemainder, Op::kSignedDivide,
                Op::kSignedRemainder, Op::kShiftLeft, Op::kShiftRight,
                Op::kArithmeticShiftRight, Op::kAnd, Op::kOr, Op::kXor}) {
    EXPECT_FALSE(is_elsewhere(terms_.Binary(op, v, x_wide_)));
    EXPECT_FALSE(is_elsewhere(terms_.Binary(op, x_wide_, v)));
  }
  EXPECT_FALSE(is_elsewhere(terms_.Multiply(v, x_wide_)));
  for (Op op : {Op::kUnsignedLess, Op::kSignedLess}) {
    EXPECT_FALSE(
        is_elsewhere(terms_.Choose(terms_.Less(op, v, x_wide_), at_, x_wide_)));
  }
  // A place that is found by the address says which it is.
  TermRef part = terms_.Extract(v, 0, kByte);
  TermRef wide = terms_.ZeroExtend(part, kAddress);
  TermRef at_part = terms_.Add(at_, wide);
  terms_.Derive(at_part, at_);
  for (TermRef memory : {terms_.Fill(memory_, at_, at_, part),
                         terms_.Fill(memory_, at_, wide, byte),
                         terms_.Fill(memory_, at_part, at_, byte),
                         terms_.Store(memory_, at_part, byte),
                         terms_.Copy(memory_, at_part, memory_, at_, at_),
                         terms_.Copy(memory_, at_, memory_, at_part, at_),
                         terms_.Copy(memory_, at_, memory_, at_, wide)}) {
    EXPECT_FALSE(is_elsewhere(load(memory)));
  }
  EXPECT_FALSE(is_elsewhere(terms_.Load(terms_.Table(0), at_part, kAddress)));
  // Which variable it is in says nothing, but where in it does.
  auto in_v = [&](TermRef base, TermRef offset) {
    TermRef place = terms_.Add(base, offset);
    terms_.Derive(place, base);
    return terms_.Load(memory_, place, kAddress);
  };
  EXPECT_TRUE(is_elsewhere(terms_.Load(memory_, v, kAddress)));
  EXPECT_TRUE(is_elsewhere(terms_.Load(memory_, terms_.Add(v, few), kAddress)));
  EXPECT_TRUE(is_elsewhere(in_v(v, x_wide_)));
  EXPECT_FALSE(is_elsewhere(in_v(w, wide)));
  // So does how far it is from there to a number that is known.
  EXPECT_FALSE(is_elsewhere(in_v(v, terms_.Subtract(v, x_wide_))));
  // It is `v` that says where in the other.
  EXPECT_FALSE(is_elsewhere(in_v(at_, v)));
  // No longer known to be in `v`.
  TermRef either = terms_.Add(v, x_wide_);
  terms_.Derive(either, x_wide_);
  EXPECT_FALSE(is_elsewhere(terms_.Load(memory_, either, kAddress)));
}

// No proof: tried none, as this makes terms of any memory, on the heap, which
// Crux cannot run.
TEST_F(FormsTest, AGlobalIsApartFromVariablesAndFromThoseThatAreAlone) {
  TermRef v = terms_.Variable("v", {.size = 1});
  TermRef one = terms_.Symbol(kAddress, "@one");
  TermRef two = terms_.Symbol(kAddress, "@two");
  TermRef shared = terms_.Symbol(kAddress, "@shared");
  terms_.PlaceGlobal(one, /*is_alone=*/true);
  terms_.PlaceGlobal(two, /*is_alone=*/true);
  terms_.PlaceGlobal(shared, /*is_alone=*/false);
  TermRef in_one = terms_.Add(one, x_);
  EXPECT_EQ(terms_.GlobalOf(in_one), one);
  // In none: two of them, the distance of two, one with a variable, a variable.
  EXPECT_EQ(terms_.GlobalOf(terms_.Add(one, two)), nullptr);
  EXPECT_EQ(terms_.GlobalOf(terms_.Subtract(x_, two)), nullptr);
  EXPECT_EQ(terms_.GlobalOf(terms_.Add(one, v)), nullptr);
  EXPECT_EQ(terms_.GlobalOf(terms_.Add(v, x_)), nullptr);
  EXPECT_EQ(terms_.GlobalOf(terms_.Add(at_, x_)), nullptr);
  EXPECT_TRUE(terms_.IsElsewhere(in_one, two));
  EXPECT_TRUE(terms_.IsElsewhere(in_one, v));
  EXPECT_TRUE(terms_.IsElsewhere(v, shared));
  EXPECT_FALSE(terms_.IsElsewhere(in_one, one));
  EXPECT_FALSE(terms_.IsElsewhere(one, shared));
  EXPECT_FALSE(terms_.IsElsewhere(shared, one));
  EXPECT_FALSE(terms_.IsElsewhere(one, x_));
  EXPECT_FALSE(terms_.IsElsewhere(x_, one));
}

TEST_F(FormsTest, WhatACallLeavesHasOnlyTheAddressesItKnew) {
  TermRef v = terms_.Variable("v", {.size = 1});
  TermRef w = terms_.Variable("w", {.size = 1});
  terms_.Give(memory_);
  terms_.Give(at_);
  auto variables = [&](TermRef term) {
    std::array terms = {term};
    return terms_.VariablesIn(terms);
  };
  using Variables = absl::btree_set<TermRef>;
  TermRef few = terms_.Constant(kAddress, kFew);
  EXPECT_THAT(variables(memory_), Optional(Variables()));
  EXPECT_THAT(variables(terms_.Add(v, few)), Optional(Variables({v})));
  TermRef holds_w = terms_.Store(memory_, at_, w);
  EXPECT_THAT(variables(holds_w), Optional(Variables({w})));
  // Where it is written says nothing of what is.
  EXPECT_THAT(variables(terms_.Store(memory_, v, few)), Optional(Variables()));
  EXPECT_THAT(variables(terms_.Load(holds_w, at_, kAddress)),
              Optional(Variables({w})));
  EXPECT_EQ(variables(terms_.Load(holds_w, x_wide_, kAddress)), std::nullopt);
  EXPECT_THAT(variables(terms_.Copy(memory_, at_, holds_w, at_, at_)),
              Optional(Variables({w})));
  // Of bits, what is written elsewhere counts too.
  TermRef bits = terms_.FreshMemory("bits", /*cell=*/1);
  terms_.Give(bits);
  TermRef written = terms_.Store(bits, v, terms_.Equal(w, few));
  EXPECT_THAT(variables(terms_.Load(written, at_, 1)),
              Optional(Variables({w})));
  // Another number may be any address.
  EXPECT_EQ(variables(x_wide_), std::nullopt);
  EXPECT_EQ(variables(terms_.Apply(kAddress, "f", {at_})), std::nullopt);
  TermRef left = terms_.AnyMemory("left");
  EXPECT_EQ(variables(left), std::nullopt);
  EXPECT_FALSE(terms_.IsElsewhere(terms_.Load(left, at_, kAddress), v));
  TermRef told = terms_.AnyMemory("told");
  terms_.KnowsOnly(told, {w});
  EXPECT_THAT(variables(told), Optional(Variables({w})));
  EXPECT_TRUE(terms_.IsElsewhere(terms_.Load(told, at_, kAddress), v));
  EXPECT_FALSE(terms_.IsElsewhere(terms_.Load(told, at_, kAddress), w));
  // Told of others, it may have those too, whatever was found out before.
  terms_.KnowsOnly(told, {w});
  EXPECT_THAT(variables(told), Optional(Variables({w})));
  terms_.KnowsOnly(told, {v});
  EXPECT_THAT(variables(told), Optional(Variables({v, w})));
  EXPECT_FALSE(terms_.IsElsewhere(terms_.Load(told, at_, kAddress), v));
  EXPECT_FALSE(terms_.IsElsewhere(terms_.Load(told, at_, kAddress), w));
}

// No proof: tried none, as above.
TEST_F(FormsTest, WhatTheProgramDoesMaySayWhereAVariableIs) {
  terms_.Give(memory_);
  terms_.Give(x_wide_);
  terms_.GiveAddress(at_);
  TermRef held = terms_.FreshSymbol(kAddress, "held");
  terms_.KnowsOnly(held, {});
  TermRef v = terms_.Variable("v", {.size = 1});
  TermRef w = terms_.Variable("w", {.size = 1});
  TermRef read = terms_.Load(memory_, at_, kAddress);
  std::array numbers = {x_wide_, held, read};
  for (TermRef number : numbers) EXPECT_TRUE(terms_.IsElsewhere(number, v));
  // How far two places in one variable are says nothing of where it is.
  TermRef one = terms_.Constant(kAddress, 1);
  terms_.Tell(std::array{terms_.Subtract(terms_.Add(v, one), v)});
  EXPECT_THAT(terms_.told(), testing::IsEmpty());
  terms_.Tell(std::array{terms_.Equal(terms_.Both(v, one), one)});
  EXPECT_THAT(terms_.told(), testing::ElementsAre("v"));
  for (TermRef number : numbers) {
    EXPECT_FALSE(terms_.IsElsewhere(number, v));
    EXPECT_TRUE(terms_.IsElsewhere(number, w));
    EXPECT_THAT(terms_.VariablesIn(std::array{number}),
                Optional(absl::btree_set<TermRef>({v})));
  }
  // An address that was given is in what was there.
  EXPECT_TRUE(terms_.IsElsewhere(at_, v));
  // What a call is given, and what is there in the memory.
  TermRef x = terms_.Variable("x", {.size = 1});
  terms_.TellOfFound(terms_.Store(memory_, at_, x), std::array{at_});
  EXPECT_THAT(terms_.told(), testing::ElementsAre("v", "x"));
  terms_.Variable("y", {.size = 1});
  // Of a number that nothing is known of any may be in it.
  terms_.Tell(std::array{terms_.FreshSymbol(1, "any")});
  EXPECT_THAT(terms_.told(), testing::ElementsAre("v", "w", "x", "y"));
  terms_.Variable("z", {.size = 1});
  terms_.TellOfFound(memory_, std::array{terms_.FreshSymbol(kAddress, "any")});
  EXPECT_THAT(terms_.told(), testing::ElementsAre("v", "w", "x", "y", "z"));
  // It is so from the start of the next proof.
  Terms next;
  next.TellAgain(terms_.told());
  TermRef number = next.Symbol(kAddress, "n");
  next.Give(number);
  EXPECT_FALSE(next.IsElsewhere(number, next.Variable("v", {.size = 1})));
  EXPECT_TRUE(next.IsElsewhere(number, next.Variable("u", {.size = 1})));
}

// No proof: tried none, as above.
TEST_F(FormsTest, WhatIsMadeOfAMemoryIsAnotherTermWhereItHasOthers) {
  TermRef v = terms_.Variable("v", {.size = 1});
  auto made = [&](TermRef memory) {
    return terms_.ApplyInside(kAddress, "f", {at_}, memory);
  };
  // No property is proven.
  EXPECT_EQ(made(memory_), terms_.Apply(kAddress, "f", {at_}));
  terms_.Give(memory_);
  terms_.Give(at_);
  TermRef holds_v = terms_.Store(memory_, at_, v);
  TermRef of_none = made(memory_);
  TermRef of_v = made(holds_v);
  TermRef of_any = made(terms_.AnyMemory("any"));
  EXPECT_EQ(made(memory_), of_none);
  EXPECT_NE(of_none, of_v);
  EXPECT_NE(of_none, of_any);
  EXPECT_NE(of_v, of_any);
  EXPECT_TRUE(terms_.IsElsewhere(of_none, v));
  EXPECT_FALSE(terms_.IsElsewhere(of_v, v));
  EXPECT_FALSE(terms_.IsElsewhere(of_any, v));
}

// No proof: tried none, as this makes terms of any memory, on the heap, which
// Crux cannot run.
TEST_F(FormsTest, AStoreInAnArrayIsOfOneElement) {
  constexpr uint64_t kSize = 16;
  constexpr uint64_t kElement = 4;
  TermRef array = terms_.Variable("array", {.size = kSize});
  TermRef index = terms_.Symbol(kAddress, "index");
  auto of_index = [&](uint64_t size) {
    return terms_.Multiply(index, terms_.Constant(kAddress, size));
  };
  TermRef second = terms_.AddConstant(array, kElement);
  auto load = [&](TermRef base, TermRef offset) {
    TermRef to = terms_.Add(base, offset);
    return terms_.Load(terms_.Store(memory_, to, x_), second, kInt);
  };
  TermRef is_second =
      terms_.Equal(of_index(kElement), terms_.Constant(kAddress, kElement));
  TermRef from_before = terms_.Load(memory_, second, kInt);
  EXPECT_EQ(load(array, of_index(kElement)),
            terms_.Choose(is_second, x_, from_before));
  // Two that go over the end of an element, and one that is in no array.
  EXPECT_EQ(load(array, of_index(kElement / 2))->op, Op::kLoad);
  EXPECT_EQ(load(array, terms_.AddConstant(of_index(kElement), 1))->op,
            Op::kLoad);
  EXPECT_EQ(load(at_, of_index(kElement))->op, Op::kLoad);
  // Elements of three bytes are not in step after the last address.
  constexpr int kThree = 24;
  TermRef small = terms_.Symbol(kThree, "small");
  TermRef stored =
      terms_.Store(memory_, terms_.Add(array, of_index(kThree / kByte)), small);
  EXPECT_EQ(terms_.Load(stored, array, kThree)->op, Op::kLoad);
}

// No proof: tried none, as this makes terms of any memory, on the heap, which
// Crux cannot run.
TEST_F(FormsTest, ACopyOfAFewBytesIsAStoreOfEachNumber) {
  TermRef from = terms_.Symbol(kAddress, "from");
  TermRef other = terms_.AnyMemory("other");
  auto copied = [&](TermRef memory, uint64_t offset, int width) {
    TermRef number =
        terms_.Load(other, terms_.AddConstant(from, offset), width);
    return terms_.Store(memory, terms_.AddConstant(at_, offset), number);
  };
  constexpr uint64_t kWord = 8;
  constexpr uint64_t kSize = kWord + 4 + 1;
  TermRef all = copied(memory_, 0, kAddress);
  all = copied(all, kWord, kInt);
  all = copied(all, kSize - 1, kByte);
  auto copy = [&](uint64_t size) {
    return terms_.CopyWords(memory_, at_, other, from,
                            terms_.Constant(kAddress, size));
  };
  EXPECT_EQ(copy(kSize), all);
  EXPECT_EQ(copy(4 * kWord)->op, Op::kStore);
  EXPECT_EQ(copy((4 * kWord) + 1)->op, Op::kCopy);
}

// Memory is told by words where it can be. At any address, a multiple of
// something or not, a load has to give the bytes that it has.
//
// No proof: tried none, as this is what the solver makes of a text.
TEST_F(FormsTest, AMemoryOfWordsHasTheSameBytes) {
  TermRef from = terms_.Symbol(kAddress, "from");
  Solver solver(Z3_PATH);
  auto ask = [&](TermRef goal) {
    std::string question = Question({}, goal, {});
    EXPECT_THAT(question, HasSubstr("(Array (_ BitVec 61) (_ BitVec 64))"));
    return solver.Ask(question, Effort::kLong);
  };
  TermRef word = terms_.Symbol(kAddress, "word");
  // `memory` once `number` is stored at `at`: a byte of the number, or what it
  // was.
  auto after = [&](TermRef memory, TermRef at,
                   TermRef number ABSL_ATTRIBUTE_LIFETIME_BOUND) {
    TermRef byte = terms_.Load(memory, from, kByte);
    for (int i = 0; i < number->width / kByte; ++i) {
      TermRef is_here =
          terms_.Equal(from, terms_.AddConstant(at, static_cast<uint64_t>(i)));
      byte = terms_.Choose(is_here, terms_.Extract(number, i * kByte, kByte),
                           byte);
    }
    return byte;
  };
  TermRef stored = terms_.Store(memory_, at_, word);
  TermRef now = terms_.Load(stored, from, kByte);
  EXPECT_THAT(ask(terms_.Equal(now, after(memory_, at_, word))),
              IsOkAndHolds(Answer::kHolds));
  EXPECT_THAT(ask(terms_.Equal(now, terms_.Load(memory_, from, kByte))),
              IsOkAndHolds(Answer::kFails));

  TermRef byte = terms_.Symbol(kByte, "byte");
  TermRef other = terms_.Symbol(kAddress, "other");
  now = terms_.Load(terms_.Store(stored, other, byte), from, kByte);
  EXPECT_THAT(ask(terms_.Equal(now, after(stored, other, byte))),
              IsOkAndHolds(Answer::kHolds));

  TermRef loaded = terms_.Load(memory_, from, kAddress);
  for (int i = 0; i < kAddress / kByte; ++i) {
    TermRef at = terms_.AddConstant(from, static_cast<uint64_t>(i));
    EXPECT_THAT(ask(terms_.Equal(terms_.Extract(loaded, i * kByte, kByte),
                                 terms_.Load(memory_, at, kByte))),
                IsOkAndHolds(Answer::kHolds));
  }
}

// No proof: tried none, as this makes a text, on the heap, which Crux cannot
// run.
TEST_F(FormsTest, OnlyLoadsAndStoresOfWordsAndBytesAreOfWords) {
  TermRef word = terms_.Load(memory_, at_, kAddress);
  TermRef from = terms_.Symbol(kAddress, "from");
  TermRef size = terms_.Symbol(kAddress, "size");
  TermRef byte = terms_.Symbol(kByte, "byte");
  auto is_of_words = [&](TermRef term) {
    std::array facts = {terms_.Equal(word, from)};
    std::string question = Question(
        facts, terms_.Equal(term, terms_.Constant(term->width, 0)), {});
    return absl::StrContains(question, "(_ BitVec 61)");
  };
  auto after = [&](TermRef memory) { return terms_.Load(memory, from, kByte); };
  EXPECT_TRUE(is_of_words(after(memory_)));
  EXPECT_FALSE(is_of_words(terms_.Load(memory_, from, kInt)));
  EXPECT_FALSE(is_of_words(after(terms_.Store(memory_, at_, x_))));
  EXPECT_FALSE(is_of_words(after(terms_.Fill(memory_, at_, size, byte))));
  EXPECT_FALSE(is_of_words(
      after(terms_.Copy(memory_, at_, terms_.AnyMemory("other"), at_, size))));
  // Bytes alone are faster as they are.
  EXPECT_THAT(Question({}, terms_.Equal(after(memory_), byte), {}),
              Not(HasSubstr("(_ BitVec 61)")));
}

TEST_F(FormsTest, TheSolverPutsVariablesApart) {
  constexpr uint64_t kSize = 16;
  TermRef v = terms_.Variable("v", {.size = kSize});
  TermRef w = terms_.Variable("w", {.size = kSize});
  auto number = [&](uint64_t value) {
    return terms_.Constant(kAddress, value);
  };
  Solver solver(Z3_PATH);
  auto ask = [&](TermRef goal) {
    return solver.Ask(Question({}, goal, {}), Effort::kShort);
  };
  auto differ = [&](TermRef a ABSL_ATTRIBUTE_LIFETIME_BOUND, TermRef b) {
    return terms_.Not(terms_.Equal(a, b));
  };
  EXPECT_THAT(ask(differ(terms_.AddConstant(v, kSize - 1), w)),
              IsOkAndHolds(Answer::kHolds));
  EXPECT_THAT(ask(differ(v, terms_.AddConstant(w, kSize - 1))),
              IsOkAndHolds(Answer::kHolds));
  // The end of one may be the begin of the other.
  EXPECT_THAT(ask(differ(terms_.AddConstant(v, kSize), w)),
              IsOkAndHolds(Answer::kFails));
  EXPECT_THAT(ask(differ(v, number(0))), IsOkAndHolds(Answer::kHolds));
  EXPECT_THAT(ask(differ(terms_.AddConstant(v, kSize), number(0))),
              IsOkAndHolds(Answer::kHolds));
  // As whole numbers, too.
  struct Sums {
    TermRef goal;
    Answer answer;
  };
  for (auto [goal, answer] :
       {Sums{.goal = differ(terms_.AddConstant(v, kSize - 1), w),
             .answer = Answer::kHolds},
        Sums{.goal = differ(v, terms_.AddConstant(w, kSize - 1)),
             .answer = Answer::kHolds},
        Sums{.goal = differ(terms_.AddConstant(v, kSize), w),
             .answer = Answer::kFails},
        Sums{.goal = differ(v, number(0)), .answer = Answer::kHolds},
        Sums{.goal = differ(terms_.AddConstant(v, kSize), number(0)),
             .answer = Answer::kHolds}}) {
    EXPECT_THAT(solver.Ask(QuestionOfSums({}, goal), Effort::kShort),
                IsOkAndHolds(answer))
        << Text(goal);
  }
}

TEST_F(FormsTest, TextNamesEachOperation) {
  TermRef bit = terms_.Symbol(1, "bit");
  TermRef byte = terms_.Symbol(kByte, "byte");
  TermRef size = terms_.Symbol(kAddress, "size");
  EXPECT_EQ(Text(terms_.Choose(bit, x_, y_)), "ite32(bit, x, y)");
  EXPECT_EQ(Text(terms_.SignExtend(byte, kInt)), "sext32(byte)");
  EXPECT_EQ(Text(terms_.Extract(x_, 8, 8)), "bits8(x)");
  EXPECT_EQ(Text(terms_.Load(terms_.Table(3), size, kByte)),
            "load8(table3, size)");
  EXPECT_EQ(Text(terms_.Store(memory_, at_, byte)), "store0(memory, at, byte)");
  EXPECT_EQ(Text(terms_.Fill(memory_, at_, size, byte)),
            "fill0(memory, at, size, byte)");
  EXPECT_EQ(Text(terms_.Copy(memory_, at_, memory_, size, size)),
            "copy0(memory, at, memory, size, size)");
}

// The same question of others, for example of what a memory has when a place is
// gone through once more. What is not the same is asked of its own.
TEST_F(FormsTest, AQuestionIsAskedOnceWhateverItsTermsAreCalled) {
  Solver solver(Z3_PATH);
  struct Asked {
    TermRef goal;
    Answer answer;
    int questions;
  };
  TermRef u = terms_.Symbol(kInt, "u");
  TermRef v = terms_.Symbol(kInt, "v");
  TermRef number = terms_.Constant(kInt, 1);
  TermRef other = terms_.Constant(kInt, 2);
  auto less = [&](TermRef a, TermRef b) {
    return terms_.Less(Op::kUnsignedLess, a, b);
  };
  for (auto [goal, answer, questions] :
       {Asked{.goal = terms_.Not(terms_.Both(less(x_, y_), less(y_, x_))),
              .answer = Answer::kHolds,
              .questions = 1},
        Asked{.goal = terms_.Not(terms_.Both(less(u, v), less(v, u))),
              .answer = Answer::kHolds,
              .questions = 1},
        Asked{.goal = terms_.Not(terms_.Both(less(u, v), less(v, x_))),
              .answer = Answer::kFails,
              .questions = 2},
        Asked{.goal = terms_.Not(terms_.Both(less(u, v), less(u, v))),
              .answer = Answer::kFails,
              .questions = 3},
        Asked{
            .goal = less(x_, number), .answer = Answer::kFails, .questions = 4},
        Asked{
            .goal = less(u, number), .answer = Answer::kFails, .questions = 4},
        Asked{.goal = less(u, other),
              .answer = Answer::kFails,
              .questions = 5}}) {
    EXPECT_THAT(solver.Ask(Question({}, goal, {}), Effort::kShort),
                IsOkAndHolds(answer))
        << Text(goal);
    EXPECT_EQ(solver.questions(), questions) << Text(goal);
  }
  // A number that is written like a name is none.
  int before = solver.questions();
  for (std::string_view numbers : {"#x10 #x11", "#x10 #x12"}) {
    std::string question =
        absl::StrCat("(assert (= ", numbers, "))\n(check-sat)\n");
    EXPECT_THAT(solver.Ask(question, Effort::kShort),
                IsOkAndHolds(Answer::kHolds));
    EXPECT_EQ(solver.questions(), ++before) << numbers;
  }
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
        terms_.Less(Op::kUnsignedLess, terms_.Constant(kAddress, most), x_))};
  }
  // That what `more` adds to `x` makes it no less.
  TermRef IsNoLess(TermRef more ABSL_ATTRIBUTE_LIFETIME_BOUND)
      ABSL_ATTRIBUTE_LIFETIME_BOUND {
    return terms_.Not(terms_.Less(Op::kUnsignedLess, more, x_));
  }

  Terms terms_;
  TermRef x_ = terms_.Symbol(kAddress, "x");
  TermRef half_ =
      terms_.Binary(Op::kShiftRight, x_, terms_.Constant(kAddress, 1));
};

TEST_F(SizesTest, ASumThatFitsIsNoLessThanItsPart) {
  TermRef sum = terms_.AddConstant(terms_.Add(x_, half_), kFew);
  EXPECT_TRUE(
      FollowsFromSizes(terms_, AtMost(uint64_t{1} << 62), IsNoLess(sum)));
}

TEST_F(SizesTest, ASumThatFitsIsMoreThanItsPart) {
  TermRef less =
      terms_.Less(Op::kUnsignedLess, x_, terms_.AddConstant(x_, kLess));
  EXPECT_TRUE(FollowsFromSizes(terms_, AtMost(9), less));
  EXPECT_FALSE(FollowsFromSizes(terms_, {}, less));
  // What is added is at least 1 only if it does not wrap.
  TermRef small = terms_.AddConstant(half_, 1);
  less = terms_.Less(Op::kUnsignedLess, x_, terms_.Add(x_, small));
  EXPECT_TRUE(FollowsFromSizes(terms_, AtMost(9), less));
  TermRef any = terms_.AddConstant(terms_.Symbol(kAddress, "y"), 1);
  std::vector<TermRef> facts = AtMost(kMostX);
  facts.push_back(
      terms_.Less(Op::kUnsignedLess, any, terms_.Constant(kAddress, kMostX)));
  less = terms_.Less(Op::kUnsignedLess, x_, terms_.Add(x_, any));
  EXPECT_FALSE(FollowsFromSizes(terms_, facts, less));
}

TEST_F(SizesTest, WhetherTwoDifferIsNoSize) {
  TermRef differ =
      terms_.Binary(Op::kXor, terms_.Symbol(1, "a"), terms_.Symbol(1, "b"));
  EXPECT_FALSE(FollowsFromSizes(terms_, {}, differ));
  std::array facts = {differ};
  EXPECT_FALSE(
      FollowsFromSizes(terms_, facts,
                       terms_.Not(terms_.Less(Op::kUnsignedLess, x_,
                                              terms_.Constant(kAddress, 2)))));
}

TEST_F(SizesTest, ASumThatMayWrapSaysNothing) {
  TermRef sum = terms_.AddConstant(terms_.Add(x_, half_), kFew);
  EXPECT_FALSE(FollowsFromSizes(terms_, {}, IsNoLess(sum)));
  EXPECT_FALSE(
      FollowsFromSizes(terms_, AtMost(uint64_t{3} << 62), IsNoLess(sum)));
}

TEST_F(SizesTest, ASumWithoutThePartSaysNothing) {
  TermRef sum = terms_.AddConstant(half_, kFew);
  EXPECT_FALSE(FollowsFromSizes(terms_, AtMost(100), IsNoLess(sum)));
}

TEST_F(SizesTest, ASumWithLessOfThePartSaysNothing) {
  std::vector<TermRef> facts = AtMost(kMuch);
  TermRef twice = terms_.Add(x_, x_);
  TermRef goal = terms_.Not(
      terms_.Less(Op::kUnsignedLess, terms_.AddConstant(x_, 1), twice));
  EXPECT_FALSE(FollowsFromSizes(terms_, facts, goal));
}

TEST_F(SizesTest, ASumOfFewBitsIsLessThanANumber) {
  TermRef sum = terms_.Add(half_, terms_.Constant(kAddress, 1));
  auto is_less = [&](Op op, uint64_t than) {
    return FollowsFromSizes(
        terms_, AtMost(kLimit),
        terms_.Less(op, sum, terms_.Constant(kAddress, than)));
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
  TermRef y = terms_.Symbol(kAddress, "y");
  auto is_at_least = [&](TermRef number ABSL_ATTRIBUTE_LIFETIME_BOUND,
                         uint64_t least) {
    return terms_.Not(terms_.Less(Op::kUnsignedLess, number,
                                  terms_.Constant(kAddress, least)));
  };
  TermRef other_way = terms_.Subtract(terms_.Constant(kAddress, 0), y);
  std::vector<TermRef> facts = AtMost(kMostX);
  facts.push_back(is_at_least(y, kFar));
  TermRef twice = terms_.Add(x_, x_);
  TermRef after = terms_.Add(y, twice);
  TermRef before = terms_.Subtract(y, twice);
  EXPECT_TRUE(FollowsFromSizes(terms_, facts, is_at_least(before, 2)));
  EXPECT_FALSE(FollowsFromSizes(terms_, facts, is_at_least(before, 3)));
  // It may wrap.
  EXPECT_FALSE(FollowsFromSizes(terms_, facts, is_at_least(after, 2)));
  facts.push_back(is_at_least(other_way, kFar - 1));
  EXPECT_TRUE(FollowsFromSizes(terms_, facts, is_at_least(after, 2)));
  facts.back() = is_at_least(other_way, kFar - 2);
  EXPECT_FALSE(FollowsFromSizes(terms_, facts, is_at_least(after, 2)));
}

TEST_F(SizesTest, WhatIsChosenWhereItIsSmallIsSmall) {
  TermRef limit = terms_.Constant(kAddress, kLimit);
  TermRef small = terms_.Choose(terms_.Less(Op::kUnsignedLess, x_, limit), x_,
                                terms_.Constant(kAddress, kLess));
  EXPECT_EQ(Most({}, small), 9);
  // The same with a mask.
  TermRef is_small = terms_.Less(Op::kUnsignedLess, x_, limit);
  TermRef mask = terms_.Subtract(terms_.Constant(kAddress, 0),
                                 terms_.ZeroExtend(is_small, kAddress));
  EXPECT_EQ(Most({}, terms_.Binary(Op::kAnd, x_, mask)), 9);
}

TEST_F(SizesTest, ANumberWithoutASignBitIsNoLargerWhenItIsWidened) {
  TermRef byte = terms_.Symbol(kByte, "byte");
  TermRef wide = terms_.SignExtend(byte, kAddress);
  EXPECT_EQ(Most({}, wide), ~uint64_t{0});
  std::array facts = {
      terms_.Less(Op::kUnsignedLess, byte, terms_.Constant(kByte, kMuch))};
  EXPECT_EQ(Most(facts, wide), 99);
}

TEST_F(SizesTest, AShiftByAnUnknownNumberSaysNothing) {
  TermRef y = terms_.Symbol(kAddress, "y");
  std::vector<TermRef> facts = AtMost(kMuch);
  EXPECT_EQ(Most(facts, terms_.Binary(Op::kShiftRight, x_, y)), ~uint64_t{0});
  EXPECT_EQ(Most(facts, terms_.Binary(Op::kShiftRight, x_,
                                      terms_.Constant(kAddress, 64))),
            ~uint64_t{0});
}

TEST_F(SizesTest, OnlyAComparisonWithANumberLimits) {
  TermRef y = terms_.Symbol(kAddress, "y");
  TermRef byte = terms_.Symbol(kByte, "byte");
  TermRef wide = terms_.ZeroExtend(byte, kInt);
  auto limit = [&](uint64_t number) { return terms_.Constant(kInt, number); };
  std::array nothing = {
      terms_.Equal(x_, y),
      terms_.Not(terms_.Equal(x_, y)),
      terms_.Binary(Op::kXor, terms_.Symbol(1, "a"), terms_.Symbol(1, "b")),
      terms_.Less(Op::kUnsignedLess, x_, y),
      terms_.Less(Op::kSignedLess, x_, terms_.Constant(kAddress, kFew)),
      // This cannot be, so nothing has to follow.
      terms_.Less(Op::kSignedLess, wide, limit(0)),
      // Each number is less than -5 without a sign.
      terms_.Not(terms_.Less(Op::kSignedLess, limit(0 - kFew), wide)),
  };
  EXPECT_EQ(Most(nothing, x_), ~uint64_t{0});
  EXPECT_EQ(Most(nothing, byte), 0xff);
  std::array signed_limit = {terms_.Less(Op::kSignedLess, wide, limit(kFew))};
  EXPECT_EQ(Most(signed_limit, byte), 4);
}

TEST_F(SizesTest, WhatHasAWiderFormIsComparedAsItIs) {
  TermRef byte = terms_.Symbol(kByte, "byte");
  TermRef half = terms_.Symbol(kShort, "half");
  std::array facts = {
      terms_.Less(Op::kUnsignedLess, byte, terms_.Constant(kByte, kLimit)),
      terms_.Not(terms_.Less(Op::kUnsignedLess, half,
                             terms_.Constant(kShort, kLimit)))};
  TermRef less = terms_.Less(Op::kUnsignedLess, terms_.ZeroExtend(byte, kInt),
                             terms_.ZeroExtend(half, kInt));
  EXPECT_FALSE(FollowsFromSizes(terms_, {}, less));
  EXPECT_FALSE(FollowsFromSizes(terms_, facts, x_));
  EXPECT_TRUE(FollowsFromSizes(
      terms_, facts,
      terms_.Not(terms_.Less(Op::kUnsignedLess, terms_.Constant(kInt, 256),
                             terms_.ZeroExtend(byte, kInt)))));
}

TEST_F(SizesTest, HowFarNumbersAreIsOnlyKnownOfSmallParts) {
  TermRef y = terms_.Symbol(kAddress, "y");
  auto is_at_least = [&](TermRef number ABSL_ATTRIBUTE_LIFETIME_BOUND,
                         uint64_t least) {
    return terms_.Not(terms_.Less(Op::kUnsignedLess, number,
                                  terms_.Constant(kAddress, least)));
  };
  TermRef goal = is_at_least(terms_.Subtract(y, x_), 2);
  // x may be anything.
  std::array far = {is_at_least(y, kFar)};
  EXPECT_FALSE(FollowsFromSizes(terms_, far, goal));
  std::vector<TermRef> facts = AtMost(kMostX);
  facts.push_back(is_at_least(y, kFar));
  EXPECT_TRUE(FollowsFromSizes(terms_, facts, goal));
  // Too large a factor to say anything.
  constexpr int kLarge = 40;
  TermRef many =
      terms_.Multiply(x_, terms_.Constant(kAddress, uint64_t{1} << kLarge));
  EXPECT_FALSE(FollowsFromSizes(terms_, facts,
                                is_at_least(terms_.Subtract(y, many), 2)));
  // The difference is no sum.
  TermRef masked = terms_.Binary(Op::kAnd, x_, y);
  EXPECT_FALSE(
      FollowsFromSizes(terms_, far, is_at_least(terms_.Add(y, masked), 2)));
  // Facts of other forms and widths.
  std::array others = {
      terms_.Not(
          terms_.Less(Op::kSignedLess, y, terms_.Constant(kAddress, kFar))),
      terms_.Not(terms_.Less(Op::kUnsignedLess, y, x_)),
      terms_.Not(terms_.Less(Op::kUnsignedLess, terms_.Symbol(kByte, "byte"),
                             terms_.Constant(kByte, kFar)))};
  EXPECT_FALSE(FollowsFromSizes(terms_, others, goal));
}

class ValuesTest : public testing::Test {
 protected:
  // 1 if x has the value.
  TermRef Is(uint64_t value) ABSL_ATTRIBUTE_LIFETIME_BOUND {
    return terms_.ZeroExtend(terms_.Equal(x_, terms_.Constant(kShort, value)),
                             kInt);
  }

  Terms terms_;
  TermRef x_ = terms_.Symbol(kShort, "x");
};

TEST_F(ValuesTest, ASumOfWhichValueItIsIsOneBit) {
  TermRef sum = terms_.Add(terms_.Add(Is(1), Is(kFew)), Is(kLess));
  EXPECT_EQ(sum->op, Op::kZeroExtend);
  EXPECT_EQ(sum, terms_.Add(terms_.Add(Is(3), Is(1)), Is(5)));
  EXPECT_EQ(terms_.Subtract(sum, Is(3)), terms_.Add(Is(1), Is(5)));
  EXPECT_EQ(terms_.Subtract(sum, sum), terms_.Constant(kInt, 0));
}

TEST_F(ValuesTest, WhatIsTwiceInASumCountsTwice) {
  TermRef sum = terms_.Add(terms_.Add(Is(1), Is(kFew)), Is(kFew));
  EXPECT_EQ(terms_.Subtract(sum, terms_.Add(Is(5), Is(5))), Is(1));
}

TEST_F(ValuesTest, TheValuesOfTwoNumbersAreNotJoined) {
  TermRef y = terms_.Symbol(kShort, "y");
  TermRef either = terms_.Either(terms_.Equal(x_, terms_.Constant(kShort, 1)),
                                 terms_.Equal(y, terms_.Constant(kShort, 2)));
  TermRef sum = terms_.Add(terms_.ZeroExtend(either, kInt), Is(kLess));
  EXPECT_EQ(sum->op, Op::kLinear);
}

TEST_F(ValuesTest, WhereTheRestFailsANumberHasItsValue) {
  TermRef is_five = terms_.Equal(x_, terms_.Constant(kShort, kFew));
  TermRef y = terms_.Symbol(1, "y");
  EXPECT_TRUE(IsTrue(
      terms_.WhereTheRestFails(terms_.Either(terms_.Not(is_five), is_five))));
  TermRef is_six = terms_.Equal(x_, terms_.Constant(kShort, kFew + 1));
  EXPECT_EQ(terms_.WhereTheRestFails(
                terms_.Either(terms_.Not(is_five), terms_.Either(is_six, y))),
            terms_.Either(terms_.Not(is_five), y));
  // Nothing says that x is five here.
  TermRef either = terms_.Either(is_five, y);
  EXPECT_EQ(terms_.WhereTheRestFails(either), either);
}

TEST(SolverTest, WhatIsUnknownMayBeAnything) {
  Terms terms;
  TermRef x = terms.Symbol(kAddress, "x");
  TermRef sum = terms.AddConstant(x, 1);
  TermRef fact =
      terms.Less(Op::kUnsignedLess, sum, terms.Constant(kAddress, kFew));
  TermRef weaker =
      terms.Less(Op::kUnsignedLess, sum, terms.Constant(kAddress, kFew + 1));
  TermRef about_x = terms.Not(terms.Equal(x, terms.Constant(kAddress, kMostX)));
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

// Each beside one that is a little stronger, and false.
TEST(SolverTest, ASumIsAWholeNumberThatWraps) {
  Terms terms;
  TermRef x = terms.Symbol(kAddress, "x");
  TermRef y = terms.Symbol(kAddress, "y");
  TermRef half = terms.Symbol(kInt, "half");
  TermRef other = terms.Symbol(kInt, "other");
  auto less = [&](TermRef a ABSL_ATTRIBUTE_LIFETIME_BOUND, TermRef b) {
    return terms.Less(Op::kUnsignedLess, a, b);
  };
  auto number = [&](uint64_t value) { return terms.Constant(kAddress, value); };
  auto wide = [&](TermRef a ABSL_ATTRIBUTE_LIFETIME_BOUND) {
    return terms.ZeroExtend(a, kAddress);
  };
  auto with_sign = [&](TermRef a ABSL_ATTRIBUTE_LIFETIME_BOUND) {
    return terms.SignExtend(a, kAddress);
  };
  TermRef is_in = terms.Not(less(x, y));
  TermRef condition = terms.Symbol(1, "condition");
  TermRef memory = terms.AnyMemory("memory");
  TermRef another = terms.AnyMemory("another");
  TermRef half_of_all =
      terms.Multiply(x, number(uint64_t{1} << (kAddress - 1)));
  // chosen: the most of two numbers of 32 bits.
  constexpr uint64_t kMostOfTwo = 2 * uint64_t{0xffffffff};
  struct Pair {
    std::vector<TermRef> facts;
    TermRef holds;
    TermRef fails;
  };
  std::vector<Pair> pairs = {
      // `x` + 1 may be 0.
      {.facts = {terms.Both(condition, less(x, y))},
       .holds = terms.Not(less(y, terms.AddConstant(x, 1))),
       .fails = less(y, terms.AddConstant(x, 2))},
      {.facts = {},
       .holds = less(wide(half),
                     terms.AddConstant(terms.Add(wide(half), wide(other)), 1)),
       .fails = less(x, terms.AddConstant(x, 1))},
      {.facts = {is_in},
       .holds = terms.Not(less(x, terms.Subtract(x, y))),
       .fails = less(terms.Subtract(x, y), x)},
      {.facts = {less(x, y)},
       .holds = less(number(0), terms.Subtract(x, y)),
       .fails = terms.Not(less(x, terms.Subtract(x, y)))},
      {.facts = {},
       .holds = terms.Not(
           less(number(kMostOfTwo), terms.Add(wide(half), wide(other)))),
       .fails = less(terms.Add(wide(half), wide(other)), number(kMostOfTwo))},
      {.facts = {},
       .holds = terms.Equal(
           terms.Less(Op::kSignedLess, half, other),
           terms.Less(Op::kSignedLess, terms.AddConstant(with_sign(half), 1),
                      terms.AddConstant(with_sign(other), 1))),
       .fails = terms.Equal(less(wide(half), wide(other)),
                            less(terms.AddConstant(with_sign(half), 1),
                                 terms.AddConstant(with_sign(other), 1)))}};
  // No factor is less than this one, with a sign.
  pairs.push_back({.facts = {terms.Equal(x, number(2))},
                   .holds = less(half_of_all, number(1)),
                   .fails = less(number(0), half_of_all)});
  // Of memories only which are the same is told.
  pairs.push_back(
      {.facts = {terms.Equal(terms.Choose(condition, memory, another), memory),
                 terms.Not(terms.Equal(memory, another))},
       .holds = terms.Either(condition, less(x, terms.AddConstant(x, 1))),
       .fails = terms.Either(terms.Not(condition),
                             less(x, terms.AddConstant(x, 1)))});
  // What is read in one place is the same, but not of another memory, nor
  // somewhere else.
  TermRef next = terms.AddConstant(x, 1);
  auto read = [&](TermRef from, TermRef at) {
    return terms.AddConstant(terms.Load(from, at, kAddress), 1);
  };
  pairs.push_back({.facts = {terms.Equal(next, y)},
                   .holds = terms.Equal(read(memory, next), read(memory, y)),
                   .fails = terms.Equal(read(memory, x), read(memory, y))});
  pairs.push_back({.facts = {terms.Equal(next, y)},
                   .holds = terms.Equal(read(memory, next), read(memory, y)),
                   .fails = terms.Equal(read(memory, y), read(another, y))});
  // A sum may be where something is read, and nowhere else.
  auto load = [&](TermRef at) { return terms.Load(memory, at, kAddress); };
  pairs.push_back({.facts = {terms.Equal(next, y)},
                   .holds = terms.Equal(load(next), load(y)),
                   .fails = terms.Equal(load(next), load(x))});
  Solver solver(Z3_PATH);
  for (const auto &[facts, holds, fails] : pairs) {
    EXPECT_TRUE(HasSum(holds)) << Text(holds);
    EXPECT_THAT(solver.Ask(QuestionOfSums(facts, holds), Effort::kShort),
                IsOkAndHolds(Answer::kHolds))
        << Text(holds);
    EXPECT_THAT(solver.Ask(QuestionOfSums(facts, fails), Effort::kShort),
                IsOkAndHolds(Answer::kFails))
        << Text(fails);
  }
  // What is wider than an address is compared word by word, so none is part of
  // a question. The bound of one is right all the same: 2^128.
  std::array wide_one = {terms.Symbol(2 * kAddress, "all")};
  EXPECT_THAT(QuestionOfSums(wide_one, terms.Bool(false)),
              HasSubstr(" 340282366920938463463374607431768211456)"));
  // One bit is no number, and more than those of an address are not told.
  for (int width : {1, 2 * kAddress}) {
    EXPECT_FALSE(HasSum(
        terms.Add(terms.Symbol(width, "one"), terms.Symbol(width, "two"))));
  }
}

TEST(SolverTest, WhatIsTooHardIsUnknown) {
  // That the largest prime below 2^62 has no two factors.
  constexpr uint64_t kPrime = 4611686018427387847U;
  Terms terms;
  TermRef a = terms.Symbol(kAddress, "a");
  TermRef b = terms.Symbol(kAddress, "b");
  auto is_small = [&](TermRef factor ABSL_ATTRIBUTE_LIFETIME_BOUND) {
    return terms.Both(
        terms.Less(Op::kUnsignedLess, terms.Constant(kAddress, 1), factor),
        terms.Less(Op::kUnsignedLess, factor,
                   terms.Constant(kAddress, uint64_t{1} << kInt)));
  };
  std::vector<TermRef> facts = {is_small(a), is_small(b)};
  TermRef goal = terms.Not(
      terms.Equal(terms.Multiply(a, b), terms.Constant(kAddress, kPrime)));
  Solver solver(Z3_PATH);
  ASSERT_OK_AND_ASSIGN(Answer answer,
                       solver.Ask(Question(facts, goal, {}), Effort::kShort));
  EXPECT_EQ(answer, Answer::kUnknown);
}

constexpr auto kDivisions = std::to_array<std::pair<Op, Op>>(
    {{Op::kUnsignedDivide, Op::kUnsignedRemainder},
     {Op::kSignedDivide, Op::kSignedRemainder}});

// Bit by bit it is unknown, as above.
TEST(SolverTest, WhatADivisionMeansIsKnown) {
  constexpr uint64_t kPart = 1000;
  Solver solver(Z3_PATH);
  for (auto [divide, remainder] : kDivisions) {
    Terms terms;
    TermRef all = terms.Symbol(kAddress, "all");
    TermRef part = terms.Constant(kAddress, kPart);
    TermRef sum =
        terms.Add(terms.Multiply(terms.Binary(divide, all, part), part),
                  terms.Binary(remainder, all, part));
    EXPECT_THAT(
        solver.Ask(Question({}, terms.Equal(sum, all), {}), Effort::kShort),
        IsOkAndHolds(Answer::kHolds));
    EXPECT_THAT(
        solver.Ask(
            Question({}, terms.Equal(terms.AddConstant(sum, 1), all), {}),
            Effort::kShort),
        IsOkAndHolds(Answer::kFails));
  }
}

// The solver is told what a division means, not that it is one.
TEST(SolverTest, ADivisionGivesWhatItGivesInCpp) {
  constexpr int kWidth = 8;
  constexpr auto kNumbers = std::to_array<uint8_t>({0, 1, 7, 127, 128, 255});
  Terms terms;
  Solver solver(Z3_PATH);
  TermRef all = terms.Symbol(kWidth, "all");
  for (uint8_t by : kNumbers) {
    if (by == 0) continue;
    for (uint8_t a : kNumbers) {
      auto is = [&](Op op, int result) {
        return terms.Equal(
            terms.Binary(op, all, terms.Constant(kWidth, by)),
            terms.Constant(kWidth, static_cast<uint8_t>(result)));
      };
      auto signed_a = static_cast<int8_t>(a);
      auto signed_by = static_cast<int8_t>(by);
      TermRef each = terms.Both(
          terms.Both(is(Op::kUnsignedDivide, a / by),
                     is(Op::kUnsignedRemainder, a % by)),
          terms.Both(is(Op::kSignedDivide, signed_a / signed_by),
                     is(Op::kSignedRemainder, signed_a % signed_by)));
      std::vector<TermRef> facts = {
          terms.Equal(all, terms.Constant(kWidth, a))};
      auto answer_to = [&](TermRef goal) {
        return solver.Ask(Question(facts, goal, {}), Effort::kShort);
      };
      EXPECT_THAT(answer_to(each), IsOkAndHolds(Answer::kHolds))
          << static_cast<int>(a) << " by " << static_cast<int>(by);
      // Else anything would be proven.
      facts.push_back(each);
      EXPECT_THAT(answer_to(terms.Bool(false)), IsOkAndHolds(Answer::kFails))
          << static_cast<int>(a) << " by " << static_cast<int>(by);
    }
  }
}

TEST(SolverTest, WhatIsNoQuestionIsAnError) {
  Solver solver(Z3_PATH);
  EXPECT_THAT(absl::StrCat(solver.Ask("(nonsense)", Effort::kShort).status()),
              HasSubstr("Z3 says"));
}

}  // namespace
}  // namespace bedrock
