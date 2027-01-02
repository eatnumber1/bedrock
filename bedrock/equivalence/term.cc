// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/equivalence/term.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/attributes.h"
#include "absl/base/nullability.h"
#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/container/flat_hash_map.h"
#include "absl/container/flat_hash_set.h"
#include "absl/hash/hash.h"
#include "absl/numeric/int128.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/types/optional_ref.h"

namespace bedrock {

// NOLINTBEGIN(misc-no-recursion): it goes as deep as terms are in terms.
namespace {

// source: C's char on every target of ours, 8 bits.
constexpr int kByte = 8;
// source: the System V ABI of x86-64: an address has 64 bits.
constexpr int kAddress = 64;

bool IsCommutative(Op op) {
  return op == Op::kAnd || op == Op::kOr || op == Op::kXor ||
         op == Op::kMultiply;
}

// What Compute says of the shifts.
bool ComputeShift(Op op, int width, uint64_t a, uint64_t b, uint64_t &result) {
  auto shift = static_cast<int>(std::min<uint64_t>(b, kAddress));
  if (shift >= width) return false;
  if (op == Op::kShiftLeft) {
    result = a << shift;
    return true;
  }
  if (op == Op::kShiftRight) {
    result = a >> shift;
    return true;
  }
  if (op == Op::kArithmeticShiftRight) {
    result = static_cast<uint64_t>(SignedBits(a, width) >> shift);
    return true;
  }
  return false;
}

// Of two constants.
bool IsLess(Op op, const Term &a, const Term &b) {
  if (op == Op::kUnsignedLess) return a.value < b.value;
  return SignedBits(a.value, a.width) < SignedBits(b.value, b.width);
}

// What a division with signs, or its rest, makes of two numbers.
bool ComputeSigned(Op op, int width, uint64_t a, uint64_t b, uint64_t &result) {
  bool is_division = op == Op::kSignedDivide;
  int64_t by = SignedBits(b, width);
  bool overflows = by == -1 && a == uint64_t{1} << (width - 1);
  if ((!is_division && op != Op::kSignedRemainder) || by == 0 || overflows) {
    return false;
  }
  int64_t of = SignedBits(a, width);
  result = static_cast<uint64_t>(is_division ? of / by : of % by);
  return true;
}

// What `op` makes of two numbers, if that is defined.
bool Compute(Op op, int width, uint64_t a, uint64_t b, uint64_t &result) {
  if (op == Op::kMultiply) {
    result = a * b;
    return true;
  }
  if (op == Op::kUnsignedDivide) {
    if (b == 0) return false;
    result = a / b;
    return true;
  }
  if (op == Op::kUnsignedRemainder) {
    if (b == 0) return false;
    result = a % b;
    return true;
  }
  if (op == Op::kAnd) {
    result = a & b;
    return true;
  }
  if (op == Op::kOr) {
    result = a | b;
    return true;
  }
  if (op == Op::kXor) {
    result = a ^ b;
    return true;
  }
  return ComputeShift(op, width, a, b, result) ||
         ComputeSigned(op, width, a, b, result);
}

// The number and the values of it where `term`, a wider bit, is one, if it is
// of that form.
std::optional<std::pair<TermRef, std::vector<uint64_t>>> ValuesOf(
    TermRef term) {
  if (term->op != Op::kZeroExtend || term->arguments[0]->width != 1) {
    return std::nullopt;
  }
  const Term *absl_nullable number = nullptr;
  absl::btree_set<uint64_t> values;
  std::vector<TermRef> open = {term->arguments[0]};
  while (!open.empty()) {
    TermRef at = open.back();
    open.pop_back();
    if (at->op == Op::kOr) {
      open.insert(open.end(), at->arguments.begin(), at->arguments.end());
      continue;
    }
    if (at->op != Op::kEqual || !IsConstant(at->arguments[1]) ||
        (number != nullptr && number != at->arguments[0])) {
      return std::nullopt;
    }
    number = at->arguments[0];
    values.insert(at->arguments[1]->value);
  }
  return std::pair(&*number,
                   std::vector<uint64_t>(values.begin(), values.end()));
}

}  // namespace

uint64_t Bits(uint64_t value, int width) {
  return width >= kAddress ? value : value & ((uint64_t{1} << width) - 1);
}

uint64_t MostOf(int width) { return Bits(~uint64_t{0}, width); }

int64_t SignedBits(uint64_t value, int width) {
  if (width >= kAddress) return static_cast<int64_t>(value);
  uint64_t sign = uint64_t{1} << (width - 1);
  return static_cast<int64_t>((Bits(value, width) ^ sign) - sign);
}

size_t Terms::Hash::operator()(TermRef term) const {
  return absl::HashOf(term->op, term->width, term->value, term->arguments,
                      term->coefficients, term->name);
}

bool Terms::Same::operator()(TermRef a, TermRef b) const {
  return a->op == b->op && a->width == b->width && a->value == b->value &&
         a->arguments == b->arguments && a->coefficients == b->coefficients &&
         a->name == b->name;
}

TermRef Terms::Keep(Term term) {
  if (auto found = known_.find(&term); found != known_.end()) return *found;
  term.id = static_cast<int>(terms_.size());
  terms_.push_back(std::move(term));
  known_.insert(&terms_.back());
  return &terms_.back();
}

TermRef Terms::Make(Op op, int width, std::vector<TermRef> arguments,
                    uint64_t value) {
  return Keep({.op = op,
               .width = width,
               .value = value,
               .arguments = std::move(arguments)});
}

TermRef Terms::Constant(int width, uint64_t value) {
  if (width > kAddress) {
    std::array parts = {Constant(kAddress, value),
                        Constant(width - kAddress, 0)};
    return Concat(parts);
  }
  return Keep(
      {.op = Op::kConstant, .width = width, .value = Bits(value, width)});
}

TermRef Terms::Symbol(int width, std::string_view name) {
  return Keep({.op = Op::kSymbol, .width = width, .name = std::string(name)});
}

TermRef Terms::Variable(std::string_view name, const Extent &extent) {
  TermRef variable =
      Keep({.op = Op::kSymbol,
            .width = kAddress,
            .coefficients = {extent.size, extent.alignment, extent.depth},
            .name = std::string(name)});
  variables_.insert(variable);
  if (told_names_.contains(variable->name)) told_.insert(variable);
  return variable;
}

void Terms::Tell(absl::optional_ref<const absl::btree_set<TermRef>> variables) {
  for (TermRef variable : variables.has_value() ? *variables : variables_) {
    if (!told_.insert(variable).second) continue;
    told_names_.insert(variable->name);
    is_older_.clear();
  }
}

std::optional<Extent> ExtentOf(TermRef term) {
  if (term->op != Op::kSymbol || term->coefficients.empty()) {
    return std::nullopt;
  }
  return Extent{.size = term->coefficients[0],
                .alignment = term->coefficients[1],
                .depth = term->coefficients[2]};
}

const Term *absl_nullable VariableOf(TermRef address) {
  if (ExtentOf(address).has_value()) return address;
  if (address->op != Op::kLinear) return nullptr;
  const Term *variable = nullptr;
  for (size_t i = 0; i < address->arguments.size(); ++i) {
    if (!ExtentOf(address->arguments[i]).has_value()) continue;
    // The distance of two is in none.
    if (variable != nullptr || address->coefficients[i] != 1) return nullptr;
    variable = address->arguments[i];
  }
  return variable;
}

TermRef Terms::FreshSymbol(int width, std::string_view hint) {
  return Symbol(width, absl::StrCat(hint, "!", ++fresh_));
}

TermRef Terms::FreshMemory(std::string_view hint, int cell) {
  return Keep({.op = Op::kAnyMemory,
               .value = static_cast<uint64_t>(cell),
               .name = absl::StrCat(hint, "!", ++fresh_)});
}

TermRef Terms::AnyMemory(std::string_view name) {
  return Keep({.op = Op::kAnyMemory, .name = std::string(name)});
}

TermRef Terms::Table(uint64_t index) { return Make(Op::kTable, 0, {}, index); }

void Terms::Split(TermRef term, uint64_t factor, uint64_t &constant,
                  Parts &parts) {
  if (IsConstant(term)) {
    constant += factor * term->value;
  } else if (term->op == Op::kLinear) {
    constant += factor * term->value;
    for (size_t i = 0; i < term->arguments.size(); ++i) {
      parts.emplace_back(term->arguments[i], factor * term->coefficients[i]);
    }
  } else {
    parts.emplace_back(term, factor);
  }
}

void Terms::JoinValues(int width, Parts &parts) {
  std::vector<std::optional<std::pair<TermRef, std::vector<uint64_t>>>> found;
  for (const auto &[part, factor] : parts) found.push_back(ValuesOf(part));
  if (absl::c_count(found, std::nullopt) + 1 >=
      static_cast<ptrdiff_t>(found.size())) {
    return;
  }
  // How often the sum has each value of each number.
  absl::flat_hash_map<TermRef, absl::btree_map<uint64_t, uint64_t>> times_of;
  std::vector<TermRef> numbers;
  Parts joined;
  for (size_t i = 0; i < parts.size(); ++i) {
    const auto &of_part = found[i];
    if (!of_part.has_value()) {
      joined.push_back(parts[i]);
      continue;
    }
    const auto &[number, values] = *of_part;
    auto [times, is_new] = times_of.try_emplace(number);
    if (is_new) numbers.push_back(number);
    for (uint64_t value : values) times->second[value] += parts[i].second;
  }
  for (TermRef number : numbers) {
    absl::btree_map<uint64_t, TermRef> by_times;
    for (const auto &[value, times] : times_of[number]) {
      if (Bits(times, width) == 0) continue;
      TermRef is_value = Equal(number, Constant(number->width, value));
      auto [is_one, is_new] =
          by_times.try_emplace(Bits(times, width), is_value);
      if (!is_new) is_one->second = Either(is_one->second, is_value);
    }
    for (const auto &[times, is_one] : by_times) {
      joined.emplace_back(ZeroExtend(is_one, width), times);
    }
  }
  parts = std::move(joined);
}

TermRef Terms::Linear(int width, uint64_t constant, Parts parts) {
  JoinValues(width, parts);
  absl::c_sort(parts, [](const auto &a, const auto &b) {
    return a.first->id < b.first->id;
  });
  Term term = {
      .op = Op::kLinear, .width = width, .value = Bits(constant, width)};
  for (size_t i = 0; i < parts.size();) {
    TermRef part = parts[i].first;
    uint64_t factor = 0;
    for (; i < parts.size() && parts[i].first == part; ++i) {
      factor += parts[i].second;
    }
    factor = Bits(factor, width);
    if (factor == 0) continue;
    term.arguments.push_back(part);
    term.coefficients.push_back(factor);
  }
  if (term.arguments.empty()) return Constant(width, constant);
  if (term.value == 0 && term.arguments.size() == 1 &&
      term.coefficients[0] == 1) {
    return term.arguments[0];
  }
  return Keep(std::move(term));
}

TermRef Terms::Add(TermRef a, TermRef b) {
  uint64_t constant = 0;
  Parts parts;
  Split(a, 1, constant, parts);
  Split(b, 1, constant, parts);
  return Linear(a->width, constant, std::move(parts));
}

TermRef Terms::Subtract(TermRef a, TermRef b) {
  uint64_t constant = 0;
  Parts parts;
  Split(a, 1, constant, parts);
  Split(b, ~uint64_t{0}, constant, parts);
  return Linear(a->width, constant, std::move(parts));
}

TermRef Terms::AddConstant(TermRef a, uint64_t value) {
  return Add(a, Constant(a->width, value));
}

TermRef Terms::Multiply(TermRef a, TermRef b) {
  if (IsConstant(a)) std::swap(a, b);
  if (!IsConstant(b)) return Binary(Op::kMultiply, a, b);
  uint64_t constant = 0;
  Parts parts;
  Split(a, b->value, constant, parts);
  return Linear(a->width, constant, std::move(parts));
}

std::vector<std::pair<TermRef, TermRef>> Terms::WordsOf(TermRef a, TermRef b) {
  std::vector<std::pair<TermRef, TermRef>> words;
  for (int bit = 0; bit < a->width; bit += kAddress) {
    int width = std::min(kAddress, a->width - bit);
    words.emplace_back(Extract(a, bit, width), Extract(b, bit, width));
  }
  return words;
}

const Term *absl_nullable Terms::Joined(TermRef low, TermRef high) {
  int width = low->width + high->width;
  if (IsConstant(low) && IsConstant(high) && width <= kAddress) {
    return Constant(width, low->value | high->value << low->width);
  }
  bool are_neighbours =
      low->op == Op::kExtract && high->op == Op::kExtract &&
      low->arguments[0] == high->arguments[0] &&
      low->value + static_cast<uint64_t>(low->width) == high->value;
  if (!are_neighbours) return nullptr;
  return Extract(low->arguments[0], static_cast<int>(low->value), width);
}

TermRef Terms::Concat(std::span<const TermRef> parts) {
  std::vector<TermRef> flat;
  int width = 0;
  for (TermRef part : parts) {
    width += part->width;
    if (part->op == Op::kConcat) {
      flat.insert(flat.end(), part->arguments.begin(), part->arguments.end());
    } else {
      flat.push_back(part);
    }
  }
  std::vector<TermRef> joined;
  for (TermRef part : flat) {
    const Term *both = joined.empty() ? nullptr : Joined(joined.back(), part);
    if (both != nullptr) joined.pop_back();
    joined.push_back(both != nullptr ? both : part);
  }
  if (joined.size() == 1) return joined[0];
  return Make(Op::kConcat, width, std::move(joined));
}

TermRef Terms::Apply(int width, std::string_view name,
                     std::vector<TermRef> arguments) {
  return Keep({.op = Op::kApply,
               .width = width,
               .arguments = std::move(arguments),
               .name = std::string(name)});
}

const Term *absl_nullable Terms::Masked(TermRef a, TermRef b) {
  for (auto [mask, other] : {std::pair(a, b), std::pair(b, a)}) {
    if (mask->op == Op::kLinear && mask->value == 0 &&
        mask->arguments.size() == 1 &&
        mask->coefficients[0] == MostOf(mask->width) &&
        mask->arguments[0]->op == Op::kZeroExtend &&
        mask->arguments[0]->arguments[0]->width == 1) {
      return Choose(mask->arguments[0]->arguments[0], other,
                    Constant(mask->width, 0));
    }
  }
  return nullptr;
}

const Term *absl_nullable Terms::SideBySide(TermRef a, TermRef b) {
  for (auto [low, sum] : {std::pair(a, b), std::pair(b, a)}) {
    if (low->op != Op::kZeroExtend || sum->op != Op::kLinear ||
        sum->value != 0 || sum->arguments.size() != 1 ||
        sum->arguments[0]->op != Op::kZeroExtend) {
      continue;
    }
    std::array parts = {low->arguments[0], sum->arguments[0]->arguments[0]};
    if (parts[0]->width + parts[1]->width <= low->width &&
        sum->coefficients[0] == uint64_t{1} << parts[0]->width) {
      return ZeroExtend(Concat(parts), low->width);
    }
  }
  return nullptr;
}

const Term *absl_nullable Terms::Joined(Op op, TermRef a, TermRef b) {
  if (op == Op::kAnd) return Masked(a, b);
  return op == Op::kOr ? SideBySide(a, b) : nullptr;
}

TermRef Terms::Binary(Op op, TermRef a, TermRef b) {
  int width = a->width;
  if (width > kAddress) {
    // Of others the bits depend on one another.
    std::vector<TermRef> words;
    for (auto [x, y] : WordsOf(a, b)) words.push_back(Binary(op, x, y));
    return Concat(words);
  }
  uint64_t result = 0;
  if (IsConstant(a) && IsConstant(b) &&
      Compute(op, width, a->value, b->value, result)) {
    return Constant(width, result);
  }
  if (IsCommutative(op) &&
      (IsConstant(a) || (!IsConstant(b) && a->id > b->id))) {
    std::swap(a, b);
  }
  if (IsConstant(b)) {
    uint64_t all = Bits(~uint64_t{0}, width);
    bool is_shift = op == Op::kShiftLeft || op == Op::kShiftRight ||
                    op == Op::kArithmeticShiftRight;
    if (b->value == 0) {
      if (is_shift || op == Op::kOr || op == Op::kXor) return a;
      if (op == Op::kAnd) return b;
    }
    if (op == Op::kAnd && b->value == all) return a;
    if (op == Op::kOr && b->value == all) return b;
    if (op == Op::kShiftLeft && std::cmp_less(b->value, width)) {
      return Multiply(a, Constant(width, uint64_t{1} << b->value));
    }
    // Two exclusive ors with a constant, such as Not(Not(a)).
    if (op == Op::kXor && a->op == Op::kXor && IsConstant(a->arguments[1])) {
      return Binary(op, a->arguments[0],
                    Constant(width, a->arguments[1]->value ^ b->value));
    }
    if (op == Op::kAnd && a->op == Op::kAnd && IsConstant(a->arguments[1])) {
      return Binary(op, a->arguments[0],
                    Constant(width, a->arguments[1]->value & b->value));
    }
  }
  if (a == b) {
    if (op == Op::kAnd || op == Op::kOr) return a;
    if (op == Op::kXor) return Constant(width, 0);
  }
  if (const Term *joined = Joined(op, a, b)) return joined;
  // Of two narrow numbers it is narrow, too.
  bool is_bitwise = op == Op::kAnd || op == Op::kOr || op == Op::kXor;
  if (is_bitwise && a->op == Op::kZeroExtend) {
    TermRef inner = a->arguments[0];
    if (b->op == Op::kZeroExtend && b->arguments[0]->width == inner->width) {
      return ZeroExtend(Binary(op, inner, b->arguments[0]), width);
    }
    if (IsConstant(b) &&
        (op == Op::kAnd || Bits(b->value, inner->width) == b->value)) {
      return ZeroExtend(Binary(op, inner, Constant(inner->width, b->value)),
                        width);
    }
  }
  return Make(op, width, {a, b});
}

TermRef Terms::Equal(TermRef a, TermRef b) {
  if (a == b) return Bool(true);
  if (a->width > kAddress) {
    TermRef all = Bool(true);
    for (auto [x, y] : WordsOf(a, b)) all = Both(all, Equal(x, y));
    return all;
  }
  if (IsConstant(a) && IsConstant(b)) return Bool(a->value == b->value);
  if (IsConstant(a)) std::swap(a, b);
  if (a->width == 1 && IsConstant(b)) return b->value == 1 ? a : Not(a);
  if (IsConstant(b)) {
    if (a->op == Op::kZeroExtend) {
      int inner = a->arguments[0]->width;
      if (Bits(b->value, inner) != b->value) return Bool(false);
      return Equal(a->arguments[0], Constant(inner, b->value));
    }
    if (a->op == Op::kChoose && IsConstant(a->arguments[1]) &&
        IsConstant(a->arguments[2])) {
      return Choose(a->arguments[0], Bool(a->arguments[1] == b),
                    Bool(a->arguments[2] == b));
    }
    // The constant on one side only.
    if (a->op == Op::kLinear && a->value != 0) {
      return Equal(AddConstant(a, 0 - a->value),
                   Constant(a->width, b->value - a->value));
    }
    if (a->op == Op::kLinear && a->arguments.size() == 1 &&
        a->coefficients[0] > MostOf(a->width - 1) + 1) {
      return Equal(Subtract(Constant(a->width, 0), a),
                   Constant(a->width, 0 - b->value));
    }
    // Of an element's place in an array its number is left.
    if (a->op == Op::kLinear && a->arguments.size() == 1 &&
        a->arguments[0]->op == Op::kZeroExtend &&
        a->coefficients[0] <=
            MostOf(a->width) / MostOf(a->arguments[0]->arguments[0]->width)) {
      if (b->value % a->coefficients[0] != 0) return Bool(false);
      return Equal(a->arguments[0],
                   Constant(a->width, b->value / a->coefficients[0]));
    }
    return Make(Op::kEqual, 1, {a, b});
  }
  if (a->op == Op::kZeroExtend && b->op == Op::kZeroExtend) {
    a = a->arguments[0];
    b = b->arguments[0];
    int width = std::max(a->width, b->width);
    return Equal(ZeroExtend(a, width), ZeroExtend(b, width));
  }
  // The difference says more of two sums than they do.
  if (a->op == Op::kLinear || b->op == Op::kLinear) {
    TermRef difference = Subtract(a, b);
    if (IsConstant(difference)) return Bool(difference->value == 0);
    // Without what both have.
    auto parts = [](TermRef term) {
      return term->op == Op::kLinear ? term->arguments.size() : size_t{1};
    };
    if (parts(difference) < parts(a) + parts(b)) {
      return Equal(difference, Constant(a->width, 0));
    }
  }
  if (a->id > b->id) std::swap(a, b);
  return Make(Op::kEqual, 1, {a, b});
}

TermRef Terms::LessByWords(Op op, TermRef a, TermRef b) {
  // The highest bits that differ decide, and only they have a sign.
  std::vector<std::pair<TermRef, TermRef>> words = WordsOf(a, b);
  TermRef less = Bool(false);
  for (size_t i = 0; i < words.size(); ++i) {
    auto [x, y] = words[i];
    Op of_word = i + 1 == words.size() ? op : Op::kUnsignedLess;
    less = Either(Less(of_word, x, y), Both(Equal(x, y), less));
  }
  return less;
}

TermRef Terms::Less(Op op, TermRef a, TermRef b) {
  if (a == b) return Bool(false);
  if (a->width > kAddress) return LessByWords(op, a, b);
  if (IsConstant(a) && IsConstant(b)) return Bool(IsLess(op, *a, *b));
  if (op == Op::kUnsignedLess) {
    if (IsConstant(b) && b->value == 0) return Bool(false);
    if (IsConstant(b) && b->value == 1) return Equal(a, Constant(a->width, 0));
    if (IsConstant(a) && a->value == 0) return Not(Equal(b, a));
  }
  return Make(op, 1, {a, b});
}

TermRef Terms::Replace(std::span<const TermRef> facts, TermRef term) {
  Others others;
  for (TermRef fact : facts) {
    if (fact->op != Op::kEqual) continue;
    TermRef a = fact->arguments[0];
    TermRef b = fact->arguments[1];
    // What was read first is taken for the simpler one.
    if (b->op == Op::kLoad && a->op != Op::kLoad) std::swap(a, b);
    if (a->op == Op::kLoad) others.emplace(a, b);
  }
  return others.empty() ? term : ReplaceIn(others, term);
}

TermRef Terms::WhereTheRestFails(TermRef goal) {
  if (goal->op != Op::kOr || goal->width != 1) return goal;
  std::vector<TermRef> parts;
  std::vector<TermRef> open = {goal};
  std::vector<std::pair<TermRef, TermRef>> given;
  Others values;
  while (!open.empty()) {
    TermRef at = open.back();
    open.pop_back();
    if (at->op == Op::kOr) {
      open.insert(open.end(), at->arguments.begin(), at->arguments.end());
      continue;
    }
    TermRef equal = at->arguments.empty() ? at : at->arguments[0];
    if (at->op != Op::kXor || !IsTrue(at->arguments[1]) ||
        equal->op != Op::kEqual || !IsConstant(equal->arguments[1])) {
      parts.push_back(at);
      continue;
    }
    TermRef number = equal->arguments[0];
    TermRef value = equal->arguments[1];
    // One number does not have both values.
    if (auto [known, is_new] = values.emplace(number, value);
        !is_new && known->second != value) {
      return Bool(true);
    }
    given.emplace_back(number, value);
  }
  if (given.empty()) return goal;
  TermRef any = Bool(false);
  for (TermRef part : parts) any = Either(any, ReplaceIn(values, part));
  for (const auto &[number, value] : given) {
    any = Either(any, Not(Equal(number, value)));
  }
  return any;
}

std::vector<TermRef> Terms::SmallNumbers(std::span<const TermRef> facts,
                                         TermRef goal, uint64_t most) {
  std::vector<TermRef> numbers;
  absl::flat_hash_set<TermRef> seen;
  // With whether it is part of an address.
  std::vector<std::pair<TermRef, bool>> open = {{goal, false}};
  while (!open.empty()) {
    auto [at, in_address] = open.back();
    open.pop_back();
    if (!seen.insert(at).second) continue;
    if (in_address && at->op == Op::kLoad && Most(facts, at) <= most) {
      numbers.push_back(at);
    }
    bool has_address = at->op == Op::kLoad || at->op == Op::kStore;
    for (size_t i = 0; i < at->arguments.size(); ++i) {
      open.emplace_back(at->arguments[i],
                        in_address || (has_address && i == 1));
    }
  }
  return numbers;
}

TermRef Terms::ReplaceInMany(Others &others, TermRef term) {
  std::vector<TermRef> parts;
  parts.reserve(term->arguments.size());
  for (TermRef argument : term->arguments) {
    parts.push_back(ReplaceIn(others, argument));
  }
  if (term->op == Op::kLoad || term->op == Op::kStore) {
    if (parts == term->arguments) return term;
    return term->op == Op::kLoad ? Load(parts[0], parts[1], term->width)
                                 : Store(parts[0], parts[1], parts[2]);
  }
  if (term->op == Op::kConcat) return Concat(parts);
  if (term->op == Op::kApply) {
    return Apply(term->width, term->name, std::move(parts));
  }
  uint64_t constant = term->value;
  Parts sum;
  for (size_t i = 0; i < parts.size(); ++i) {
    Split(parts[i], term->coefficients[i], constant, sum);
  }
  return Linear(term->width, constant, std::move(sum));
}

TermRef Terms::ReplaceIn(Others &others, TermRef term) {
  if (auto found = others.find(term); found != others.end()) {
    return found->second;
  }
  auto part = [&](size_t i) { return ReplaceIn(others, term->arguments[i]); };
  TermRef made = term;
  if (term->op == Op::kLoad || term->op == Op::kStore ||
      term->op == Op::kLinear || term->op == Op::kConcat ||
      term->op == Op::kApply) {
    made = ReplaceInMany(others, term);
  } else if (term->op == Op::kAnd || term->op == Op::kOr ||
             term->op == Op::kXor) {
    made = Binary(term->op, part(0), part(1));
  } else if (term->op == Op::kEqual) {
    made = Equal(part(0), part(1));
  } else if (term->op == Op::kUnsignedLess || term->op == Op::kSignedLess) {
    made = Less(term->op, part(0), part(1));
  } else if (term->op == Op::kChoose) {
    made = Choose(part(0), part(1), part(2));
  } else if (term->op == Op::kZeroExtend) {
    made = ZeroExtend(part(0), term->width);
  } else if (term->op == Op::kSignExtend) {
    made = SignExtend(part(0), term->width);
  } else if (term->op == Op::kExtract) {
    made = Extract(part(0), static_cast<int>(term->value), term->width);
  }
  others.insert_or_assign(term, made);
  return made;
}

TermRef Terms::Not(TermRef a) { return Binary(Op::kXor, a, Bool(true)); }

TermRef Terms::Choose(TermRef condition, TermRef a, TermRef b) {
  if (IsTrue(condition) || a == b) return a;
  if (IsFalse(condition)) return b;
  if (a->width == 1 && IsTrue(a) && IsFalse(b)) return condition;
  if (a->width == 1 && IsFalse(a) && IsTrue(b)) return Not(condition);
  return Make(Op::kChoose, a->width, {condition, a, b});
}

TermRef Terms::ZeroExtend(TermRef a, int width) {
  if (a->width == width) return a;
  if (width > kAddress) {
    std::array parts = {a, Constant(width - a->width, 0)};
    return Concat(parts);
  }
  if (IsConstant(a)) return Constant(width, a->value);
  if (a->op == Op::kZeroExtend) return ZeroExtend(a->arguments[0], width);
  return Make(Op::kZeroExtend, width, {a});
}

TermRef Terms::SignExtend(TermRef a, int width) {
  if (a->width == width) return a;
  if (width > kAddress) {
    if (a->width < kAddress) a = SignExtend(a, kAddress);
    TermRef sign = Binary(Op::kArithmeticShiftRight,
                          Extract(a, a->width - kAddress, kAddress),
                          Constant(kAddress, kAddress - 1));
    std::vector<TermRef> parts = {a};
    for (int left = width - a->width; left > 0; left -= kAddress) {
      parts.push_back(Extract(sign, 0, std::min(left, kAddress)));
    }
    return Concat(parts);
  }
  if (IsConstant(a)) {
    return Constant(width,
                    static_cast<uint64_t>(SignedBits(a->value, a->width)));
  }
  if (a->op == Op::kSignExtend) return SignExtend(a->arguments[0], width);
  if (a->op == Op::kZeroExtend) return ZeroExtend(a->arguments[0], width);
  return Make(Op::kSignExtend, width, {a});
}

TermRef Terms::ExtractOfParts(TermRef a, int first_bit, int width) {
  std::vector<TermRef> parts;
  for (TermRef part : a->arguments) {
    int begin = std::max(first_bit, 0);
    int end = std::min(first_bit + width, part->width);
    if (begin < end) parts.push_back(Extract(part, begin, end - begin));
    first_bit -= part->width;
  }
  return Concat(parts);
}

TermRef Terms::LowBitsOfSum(TermRef sum, int width) {
  uint64_t constant = sum->value;
  Parts parts;
  for (size_t i = 0; i < sum->arguments.size(); ++i) {
    Split(Extract(sum->arguments[i], 0, width), sum->coefficients[i], constant,
          parts);
  }
  return Linear(width, constant, std::move(parts));
}

const Term *absl_nullable Terms::ExtractOfInner(TermRef a, int first_bit,
                                                int width) {
  if (a->op == Op::kShiftRight && IsConstant(a->arguments[1])) {
    uint64_t by = a->arguments[1]->value;
    if (std::cmp_greater(by, a->width - width - first_bit)) return nullptr;
    return Extract(a->arguments[0], static_cast<int>(by) + first_bit, width);
  }
  if (a->op != Op::kZeroExtend && a->op != Op::kSignExtend) return nullptr;
  TermRef inner = a->arguments[0];
  if (first_bit + width <= inner->width) {
    return Extract(inner, first_bit, width);
  }
  if (first_bit == 0) {
    return a->op == Op::kZeroExtend ? ZeroExtend(inner, width)
                                    : SignExtend(inner, width);
  }
  if (a->op == Op::kZeroExtend && first_bit >= inner->width) {
    return Constant(width, 0);
  }
  return nullptr;
}

TermRef Terms::Extract(TermRef a, int first_bit, int width) {
  if (first_bit == 0 && a->width == width) return a;
  if (IsConstant(a)) return Constant(width, a->value >> first_bit);
  if (a->op == Op::kExtract) {
    return Extract(a->arguments[0], static_cast<int>(a->value) + first_bit,
                   width);
  }
  if (a->op == Op::kConcat) return ExtractOfParts(a, first_bit, width);
  if (const Term *of_inner = ExtractOfInner(a, first_bit, width)) {
    return of_inner;
  }
  // The low bits of a sum are those of the low bits.
  if (first_bit == 0 && a->op == Op::kLinear) return LowBitsOfSum(a, width);
  if (a->op == Op::kChoose && (first_bit == 0 || a->width > kAddress)) {
    return Choose(a->arguments[0], Extract(a->arguments[1], first_bit, width),
                  Extract(a->arguments[2], first_bit, width));
  }
  if (first_bit == 0 &&
      (a->op == Op::kAnd || a->op == Op::kOr || a->op == Op::kXor)) {
    return Binary(a->op, Extract(a->arguments[0], 0, width),
                  Extract(a->arguments[1], 0, width));
  }
  return Make(Op::kExtract, width, {a}, static_cast<uint64_t>(first_bit));
}

void Terms::Begin(uint64_t depth) {
  begun_ = terms_.size();
  depth_ = depth;
  is_older_.clear();
}

void Terms::KnowsOnly(TermRef term, const absl::btree_set<TermRef> &variables) {
  auto [known, is_new] = known_to_.emplace(term, variables);
  if (is_new || known->second == variables) return;
  // It may have any of both, and what was found out by fewer may be wrong.
  known->second.insert(variables.begin(), variables.end());
  is_older_.clear();
}

std::vector<TermRef> Terms::OffsetIn(TermRef address) const {
  const Term *base = address;
  if (auto found = bases_.find(address); found != bases_.end()) {
    base = found->second;
  } else if (address->op == Op::kLinear && address->arguments.size() == 1 &&
             address->coefficients[0] == 1) {
    base = address->arguments[0];
  }
  if (base == nullptr ||
      (!ExtentOf(base).has_value() && !globals_.contains(base))) {
    return {address};
  }
  if (base == address) return {};
  // A base that counts twice, or as a part of another number, says how far it
  // is from there, and so where it is. So only one that counts once goes.
  std::vector<TermRef> offset;
  for (size_t i = 0; i < address->arguments.size(); ++i) {
    if (std::pair(address->arguments[i], address->coefficients[i]) !=
        std::pair(base, uint64_t{1})) {
      offset.push_back(address->arguments[i]);
    }
  }
  return offset;
}

std::vector<TermRef> Terms::NumbersIn(TermRef term) const {
  std::vector<TermRef> numbers = term->arguments;
  auto add_offset = [&](size_t address) {
    absl::c_copy(OffsetIn(term->arguments[address]),
                 std::back_inserter(numbers));
  };
  // No default: of another operation it has to be said too.
  switch (term->op) {
    case Op::kLoad:
    case Op::kStore:
    case Op::kFill:
      numbers.erase(numbers.begin() + 1);
      add_offset(1);
      break;
    case Op::kCopy:
      numbers = {term->arguments[0], term->arguments[kReadMemory],
                 term->arguments[kReadSize]};
      add_offset(1);
      add_offset(kReadAddress);
      break;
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
    case Op::kAnyMemory:
    case Op::kTable:
    case Op::kConcat:
    case Op::kApply:
      break;
  }
  return numbers;
}

void Terms::AddAll(std::span<const TermRef> terms, std::vector<Seen> &open) {
  for (TermRef term : terms) open.push_back({.term = term, .at = nullptr});
}

void Terms::AddWritten(TermRef write, std::vector<Seen> &open) const {
  AddAll(OffsetIn(write->arguments[1]), open);
  if (write->op != Op::kCopy) {
    AddAll(std::span(write->arguments).subspan(2), open);
    return;
  }
  TermRef from = write->arguments[kReadAddress];
  AddAll(OffsetIn(from), open);
  open.push_back({.term = write->arguments[kReadSize], .at = nullptr});
  open.push_back({.term = write->arguments[kReadMemory], .at = from});
}

bool Terms::MayBeInAnother(TermRef address,
                           const absl::btree_set<TermRef> &found) {
  if (GlobalOf(address) != nullptr) return false;
  return absl::c_any_of(variables_, [&](TermRef variable) {
    return !found.contains(variable) && !IsElsewhere(address, variable);
  });
}

bool Terms::AddPartOf(const Seen &memory, std::vector<Seen> &open,
                      absl::btree_set<TermRef> &variables) {
  const Term *at = memory.at;
  if (at == nullptr) return false;
  TermRef address = at;
  if (const LeftByCall *left = FindLeft(memory.term);
      left != nullptr && left->reach.has_value()) {
    const Term *variable = VariableOf(address);
    bool is_before = variable != nullptr
                         ? !left->reach->found.contains(variable)
                         : MayBeInAnother(address, left->reach->found);
    if (is_before) open.push_back({.term = left->before, .at = address});
    variables.insert(left->reach->held.begin(), left->reach->held.end());
    variables.insert(told_.begin(), told_.end());
    return true;
  }
  const std::vector<TermRef> &parts = memory.term->arguments;
  if (parts.empty()) return false;
  if (CellOf(memory.term) != 0 || !IsElsewhere(address, parts[1])) {
    AddWritten(memory.term, open);
  }
  open.push_back({.term = parts[0], .at = address});
  return true;
}

void Terms::AddPartsOf(TermRef term, std::vector<Seen> &open) const {
  if (term->op == Op::kLoad) {
    AddAll(OffsetIn(term->arguments[1]), open);
    open.push_back({.term = term->arguments[0], .at = term->arguments[1]});
  } else if (term->op == Op::kStore || term->op == Op::kFill ||
             term->op == Op::kCopy) {
    AddWritten(term, open);
    open.push_back({.term = term->arguments[0], .at = nullptr});
  } else {
    AddAll(NumbersIn(term), open);
  }
}

bool Terms::AddKnown(TermRef term, absl::btree_set<TermRef> &variables) const {
  if (given_.contains(term)) {
    if (MayBeGuessed(term)) variables.insert(told_.begin(), told_.end());
    return true;
  }
  if (ExtentOf(term).has_value()) {
    variables.insert(term);
    return true;
  }
  auto found = known_to_.find(term);
  if (found == known_to_.end()) return false;
  variables.insert(found->second.begin(), found->second.end());
  variables.insert(told_.begin(), told_.end());
  return true;
}

Terms::Variables Terms::VariablesOf(std::vector<Seen> open,
                                    absl::btree_set<TermRef> variables) {
  absl::flat_hash_set<std::pair<TermRef, const Term *>> seen;
  while (!open.empty()) {
    Seen next = open.back();
    open.pop_back();
    TermRef at = next.term;
    if (IsConstant(at) || !seen.insert({at, next.at}).second) continue;
    if (AddPartOf(next, open, variables) || AddKnown(at, variables)) continue;
    if (at->op == Op::kSymbol || at->op == Op::kAnyMemory ||
        at->op == Op::kApply) {
      return std::nullopt;
    }
    AddPartsOf(at, open);
  }
  return variables;
}

Terms::Variables Terms::VariablesIn(std::span<const TermRef> terms,
                                    absl::btree_set<TermRef> others) {
  std::vector<Seen> open;
  AddAll(terms, open);
  return VariablesOf(std::move(open), std::move(others));
}

Terms::Variables Terms::HeldBy(TermRef memory,
                               absl::btree_set<TermRef> objects) {
  absl::btree_set<TermRef> held;
  std::vector<Seen> open;
  // What is in no variable, such as a global, counts up to the last call, which
  // may have found all of that.
  bool has_rest = true;
  while (has_rest || !objects.empty()) {
    if (const LeftByCall *left = FindLeft(memory)) {
      if (!left->reach.has_value()) return std::nullopt;
      held.insert(left->reach->held.begin(), left->reach->held.end());
      absl::erase_if(objects, [&](TermRef variable) {
        return left->reach->found.contains(variable);
      });
      has_rest = false;
      memory = left->before;
      continue;
    }
    if (memory->arguments.empty()) {
      open.push_back({.term = memory, .at = nullptr});
      break;
    }
    // One by an address that is in no variable by its term counts always.
    const Term *variable = VariableOf(memory->arguments[1]);
    if (variable == nullptr || objects.contains(variable)) {
      AddWritten(memory, open);
    }
    memory = memory->arguments[0];
  }
  return VariablesOf(std::move(open), std::move(held));
}

std::optional<Terms::Reach> Terms::ReachOf(TermRef memory,
                                           std::span<const TermRef> given) {
  auto found = VariablesIn(given);
  if (!found.has_value()) return std::nullopt;
  found->insert(told_.begin(), told_.end());
  for (;;) {
    auto held = HeldBy(memory, *found);
    if (!held.has_value()) return std::nullopt;
    size_t before = found->size();
    found->insert(held->begin(), held->end());
    if (found->size() != before) continue;
    held->insert(told_.begin(), told_.end());
    return Reach{.found = *std::move(found), .held = *std::move(held)};
  }
}

void Terms::TellOfFound(TermRef memory, std::span<const TermRef> given) {
  std::optional<Reach> reach = ReachOf(memory, given);
  if (reach.has_value()) {
    Tell(reach->found);
  } else {
    Tell(std::nullopt);
  }
}

TermRef Terms::ApplyInside(int width, std::string_view name,
                           std::vector<TermRef> arguments, TermRef memory) {
  if (given_.empty()) return Apply(width, name, std::move(arguments));
  auto variables = VariablesIn(std::span(&memory, 1));
  if (!variables.has_value()) {
    return Apply(width, absl::StrCat(name, " of any"), std::move(arguments));
  }
  std::string of_these = absl::StrCat(name, " of");
  for (TermRef variable : *variables) {
    absl::StrAppend(&of_these, " ", variable->id);
  }
  TermRef term = Apply(width, of_these, std::move(arguments));
  KnowsOnly(term, *variables);
  return term;
}

bool Terms::KnowsNone(TermRef value) {
  if (given_.empty()) return true;
  auto variables = VariablesIn(std::span(&value, 1));
  return variables.has_value() && variables->empty();
}

void Terms::Derive(TermRef address, TermRef base) {
  if (address->op != Op::kLinear) return;
  auto found = bases_.find(base);
  const Term *first = found == bases_.end() ? base : found->second;
  // Else it is not known which part of the sum is the address.
  auto part = absl::c_find(address->arguments, first);
  if (part == address->arguments.end() ||
      address->coefficients[static_cast<size_t>(
          part - address->arguments.begin())] != 1) {
    return;
  }
  auto [other, is_new] = bases_.try_emplace(address, first);
  if (is_new || other->second == first) return;
  other->second = nullptr;
  // It may have been found out by the one that was known.
  is_older_.clear();
}

TermRef Terms::Within(TermRef base, uint64_t offset) {
  TermRef address = AddConstant(base, offset);
  Derive(address, base);
  return address;
}

// NOLINTNEXTLINE(misc-no-recursion): it goes as deep as terms are in terms.
bool Terms::IsOlder(TermRef term, TermRef variable) {
  if (IsConstant(term)) return true;
  bool is_told = told_.contains(variable);
  if (given_.contains(term)) return !is_told || !MayBeGuessed(term);
  if (term == variable) return false;
  if (ExtentOf(term).has_value() || term->op == Op::kTable) return true;
  if (auto found = known_to_.find(term); found != known_to_.end()) {
    return !is_told && !found->second.contains(variable);
  }
  if (term->op == Op::kSymbol || term->op == Op::kAnyMemory) {
    return !is_told && std::cmp_less(term->id, begun_) &&
           ExtentOf(variable).value_or(Extent{}).depth > depth_;
  }
  if (term->op == Op::kApply) return false;
  std::pair key(term, variable);
  if (auto found = is_older_.find(key); found != is_older_.end()) {
    return found->second;
  }
  std::vector<TermRef> parts = NumbersIn(term);
  // NOLINTNEXTLINE(misc-no-recursion): it goes as deep as terms are in terms.
  bool is_older = absl::c_all_of(
      parts, [&](TermRef part) { return IsOlder(part, variable); });
  is_older_.emplace(key, is_older);
  return is_older;
}

const Term *absl_nullable Terms::GlobalOf(TermRef address) const {
  if (globals_.contains(address)) return address;
  if (address->op != Op::kLinear) return nullptr;
  const Term *global = nullptr;
  for (size_t i = 0; i < address->arguments.size(); ++i) {
    TermRef part = address->arguments[i];
    if (!globals_.contains(part) && !ExtentOf(part).has_value()) continue;
    // The distance of two is in none.
    if (global != nullptr || address->coefficients[i] != 1) return nullptr;
    global = part;
  }
  // A variable is no global.
  return global != nullptr && globals_.contains(global) ? global : nullptr;
}

bool Terms::IsElsewhere(TermRef address, TermRef written) {
  const Term *to = VariableOf(written);
  const Term *from = VariableOf(address);
  if (to != nullptr && from != nullptr) return to != from;
  if (to == nullptr && from == nullptr) {
    to = GlobalOf(written);
    from = GlobalOf(address);
    return to != nullptr && from != nullptr && to != from && globals_.at(to) &&
           globals_.at(from);
  }
  TermRef other = to == nullptr ? written : address;
  if (GlobalOf(other) != nullptr) return true;
  if (auto found = bases_.find(other); found != bases_.end()) {
    if (found->second == nullptr) return false;
    other = found->second;
  }
  return IsOlder(other, to == nullptr ? from : to);
}

TermRef Terms::PastElsewhere(TermRef memory, TermRef address) {
  while (!memory->arguments.empty() && CellOf(memory) == 0 &&
         IsElsewhere(address, memory->arguments[1])) {
    memory = memory->arguments[0];
  }
  return memory;
}

TermRef Terms::WithoutElsewhere(TermRef memory, TermRef address) {
  std::vector<TermRef> kept;
  bool has_all = true;
  TermRef left = memory;
  for (; !left->arguments.empty() && CellOf(left) == 0;
       left = left->arguments[0]) {
    if (IsElsewhere(address, left->arguments[1])) {
      has_all = false;
    } else {
      kept.push_back(left);
    }
  }
  if (has_all) return memory;
  for (TermRef write : std::views::reverse(kept)) {
    std::vector<TermRef> arguments = write->arguments;
    arguments[0] = left;
    left = Make(write->op, write->width, std::move(arguments), write->value);
  }
  return left;
}

namespace {

// Whether numbers of `size` bytes are the same or have no byte in common, where
// one is `distance` bytes after the other. Addresses wrap at a power of 2.
bool AreWholeElements(TermRef distance, uint64_t size) {
  return distance->op == Op::kLinear && std::has_single_bit(size) &&
         distance->value % size == 0 &&
         absl::c_all_of(distance->coefficients, [&](uint64_t coefficient) {
           return coefficient % size == 0;
         });
}

// How many cells `memory` writes over the memory that it is made of, if that is
// known.
std::optional<uint64_t> LengthOf(TermRef memory) {
  TermRef last = memory->arguments.back();
  if (memory->op == Op::kStore) {
    return CellOf(memory) == 0 ? static_cast<uint64_t>(last->width / kByte) : 1;
  }
  TermRef counted = memory->op == Op::kFill ? memory->arguments[2] : last;
  if (!IsConstant(counted)) return std::nullopt;
  return counted->value;
}

}  // namespace

// NOLINTNEXTLINE(misc-no-recursion): each half is smaller.
TermRef Terms::LoadHalves(TermRef memory, TermRef address, int width) {
  if (!std::has_single_bit(static_cast<unsigned>(width))) {
    return Make(Op::kLoad, width, {memory, address});
  }
  int half = width / 2;
  TermRef second = Within(address, static_cast<uint64_t>(half / kByte));
  std::array halves = {Load(memory, address, half), Load(memory, second, half)};
  return Concat(halves);
}

// NOLINTNEXTLINE(misc-no-recursion): it goes back by a store each time.
TermRef Terms::Load(TermRef memory, TermRef address, int width) {
  bool is_bytes = CellOf(memory) == 0;
  uint64_t size = is_bytes ? static_cast<uint64_t>(width / kByte) : 1;
  for (memory = PastElsewhere(memory, address);
       memory->op != Op::kAnyMemory && memory->op != Op::kTable;
       memory = PastElsewhere(memory, address)) {
    TermRef distance = Subtract(address, memory->arguments[1]);
    TermRef last = memory->arguments.back();
    std::optional<uint64_t> written = LengthOf(memory);
    if (!written.has_value()) break;
    uint64_t length = *written;
    // Of an array on the stack: elsewhere, a condition for each store that may
    // be the one is more than the solver needs.
    if (is_bytes && memory->op == Op::kStore && length == size &&
        VariableOf(address) != nullptr && AreWholeElements(distance, size)) {
      return Choose(Equal(distance, Constant(kAddress, 0)), last,
                    Load(memory->arguments[0], address, width));
    }
    if (!IsConstant(distance)) break;
    if (distance->value >= length) {
      // It ends before, or goes on into what was written.
      if (0 - distance->value < size) return LoadHalves(memory, address, width);
      memory = memory->arguments[0];
      continue;
    }
    if (distance->value + size > length) {
      return LoadHalves(memory, address, width);
    }
    if (memory->op == Op::kCopy) {
      TermRef from = memory->arguments[kReadAddress];
      address = Add(from, distance);
      Derive(address, from);
      memory = memory->arguments[kReadMemory];
      continue;
    }
    if (!is_bytes) return last;
    if (memory->op == Op::kStore) {
      return Extract(last, static_cast<int>(distance->value) * kByte, width);
    }
    if (!IsConstant(last)) break;
    uint64_t value = 0;
    for (uint64_t i = 0; i < size; ++i) value = value << kByte | last->value;
    return Constant(width, value);
  }
  return Make(Op::kLoad, width, {WithoutElsewhere(memory, address), address});
}

TermRef Terms::Store(TermRef memory, TermRef address, TermRef value) {
  // Another thread may have read an address before it is written over.
  if (memory->op == Op::kStore && memory->arguments[1] == address &&
      memory->arguments[2]->width == value->width &&
      KnowsNone(memory->arguments[2])) {
    memory = memory->arguments[0];
  }
  return Make(Op::kStore, 0, {memory, address, value}, memory->value);
}

TermRef Terms::Fill(TermRef memory, TermRef address, TermRef size,
                    TermRef byte) {
  if (IsConstant(size) && size->value == 0) return memory;
  if (memory->op == Op::kFill && memory->arguments[1] == address &&
      memory->arguments[2] == size) {
    memory = memory->arguments[0];
  }
  return Make(Op::kFill, 0, {memory, address, size, byte}, memory->value);
}

namespace {

// source: the 8 bytes of the largest number that a load gives.
constexpr uint64_t kWord = 8;
// chosen: a struct of a few members. The solver is told of a store for each.
constexpr uint64_t kMostWords = 4;

}  // namespace

TermRef Terms::CopyWords(TermRef memory, TermRef to, TermRef from_memory,
                         TermRef from, TermRef size) {
  // The solver is told a table's bytes as they are.
  if (!IsConstant(size) || size->value > kMostWords * kWord ||
      from_memory->op == Op::kTable) {
    return Copy(memory, to, from_memory, from, size);
  }
  for (uint64_t done = 0; done < size->value;) {
    // The largest number that is left.
    uint64_t bytes = std::min(kWord, std::bit_floor(size->value - done));
    TermRef number =
        Load(from_memory, Within(from, done), static_cast<int>(bytes) * kByte);
    memory = Store(memory, Within(to, done), number);
    done += bytes;
  }
  return memory;
}

TermRef Terms::Copy(TermRef memory, TermRef to, TermRef from_memory,
                    TermRef from, TermRef size) {
  if (IsConstant(size) && size->value == 0) return memory;
  return Make(Op::kCopy, 0, {memory, to, from_memory, from, size},
              memory->value);
}

namespace {

std::string_view NameOf(Op op) {
  // By Op. The solver has the names of most, and those without one are none of
  // its operations.
  static constexpr auto kNames = std::to_array<std::string_view>(
      {"",       "",       "",      "bvmul",  "bvudiv", "bvurem",
       "bvsdiv", "bvsrem", "bvand", "bvor",   "bvxor",  "bvshl",
       "bvlshr", "bvashr", "=",     "bvult",  "bvslt",  "ite",
       "zext",   "sext",   "bits",  "load",   "",       "",
       "store",  "fill",   "copy",  "concat", "apply"});
  static_assert(kNames.size() == static_cast<size_t>(Op::kApply) + 1);
  return kNames[static_cast<size_t>(op)];
}

// source: log2 of the 8 bytes of a word.
constexpr int kInWord = 3;

// How many bits of a memory of bytes `term` loads or stores.
std::optional<int> WidthOf(TermRef term) {
  if (term->op != Op::kLoad && term->op != Op::kStore) return std::nullopt;
  if (CellOf(term->arguments[0]) != 0) return std::nullopt;
  return term->op == Op::kLoad ? term->width : term->arguments[2]->width;
}

// Whether a memory of bytes may be told as one of words: each load and store is
// of a word or of a byte, and some are of a word.
bool HasOnlyWords(std::span<const TermRef> roots) {
  std::vector<TermRef> open(roots.begin(), roots.end());
  absl::flat_hash_set<TermRef> seen;
  bool has_word = false;
  while (!open.empty()) {
    TermRef term = open.back();
    open.pop_back();
    if (!seen.insert(term).second) continue;
    int width = WidthOf(term).value_or(kByte);
    bool is_of_many = term->op == Op::kFill || term->op == Op::kCopy ||
                      term->op == Op::kTable;
    if (is_of_many || (width != kAddress && width != kByte)) return false;
    has_word = has_word || width == kAddress;
    open.insert(open.end(), term->arguments.begin(), term->arguments.end());
  }
  return has_word;
}

class SmtWriter {
 public:
  // With `has_words`, a memory of bytes is told by its words, each at an eighth
  // of its address. A solver that has to find where two pointers of a list may
  // meet takes a hundredth of the time for these.
  SmtWriter(std::string &out ABSL_ATTRIBUTE_LIFETIME_BOUND,
            std::span<const std::vector<uint8_t>> tables
                ABSL_ATTRIBUTE_LIFETIME_BOUND,
            bool has_words)
      : out_(out), tables_(tables), has_words_(has_words) {}

  // Declares `term` as any number.
  void Declare(TermRef term) {
    if (!done_.insert(term).second) return;
    absl::StrAppendFormat(&out_, "(declare-const t%d (_ BitVec %d))\n",
                          term->id, term->width);
  }

  // Defines `term` and all that it is made of.
  void Define(TermRef root) {
    std::vector<TermRef> open = {root};
    while (!open.empty()) {
      TermRef term = open.back();
      if (done_.contains(term)) {
        open.pop_back();
        continue;
      }
      size_t before = open.size();
      for (TermRef argument : term->arguments) {
        if (!done_.contains(argument)) open.push_back(argument);
      }
      if (open.size() != before) continue;
      open.pop_back();
      done_.insert(term);
      Write(term);
    }
  }

  // Says that the variables are in different places, none of them at null.
  void PlaceVariables() {
    absl::c_sort(variables_,
                 [](TermRef a, TermRef b) { return a->id < b->id; });
    auto size_of = [](TermRef variable) {
      return Number(kAddress, ExtentOf(variable).value_or(Extent{}).size);
    };
    for (size_t i = 0; i < variables_.size(); ++i) {
      std::string name = Name(variables_[i]);
      std::string size = size_of(variables_[i]);
      // Its end is an address too.
      absl::StrAppendFormat(&out_,
                            "(assert (and (bvult (_ bv0 64) %s) "
                            "(bvule %s (bvnot %s))))\n",
                            name, name, size);
      for (size_t j = 0; j < i; ++j) {
        std::string other = Name(variables_[j]);
        absl::StrAppendFormat(&out_,
                              "(assert (or (bvule (bvadd %s %s) %s) "
                              "(bvule (bvadd %s %s) %s)))\n",
                              name, size, other, other, size_of(variables_[j]),
                              name);
      }
    }
  }

  static std::string Name(TermRef term) {
    if (IsConstant(term)) return Number(term->width, term->value);
    return absl::StrCat("t", term->id);
  }

 private:
  static std::string Number(int width, uint64_t value) {
    return absl::StrCat("(_ bv", value, " ", width, ")");
  }

  std::string MemorySort(int cell) const {
    bool is_word = cell == 0 && has_words_;
    return absl::StrFormat("(Array (_ BitVec %d) (_ BitVec %d))",
                           is_word ? kAddress - kInWord : kAddress,
                           is_word ? kAddress : std::max(cell, kByte));
  }

  // The words of a memory from the one that `address` is in on, and how many
  // bits before it they begin. Only a byte is always in one.
  struct Words {
    std::string first;
    std::string second;
    std::string both;
    std::string before;
    int width = 0;
  };
  static Words WordsAt(TermRef memory, TermRef address, int width) {
    Words words;
    words.first =
        absl::StrFormat("((_ extract 63 %d) %s)", kInWord, Name(address));
    words.both = absl::StrFormat("(select %s %s)", Name(memory), words.first);
    words.width = kAddress;
    if (width > kByte) {
      words.second = absl::StrFormat("(bvadd %s %s)", words.first,
                                     Number(kAddress - kInWord, 1));
      words.both = absl::StrFormat("(concat (select %s %s) %s)", Name(memory),
                                   words.second, words.both);
      words.width += kAddress;
    }
    words.before =
        absl::StrFormat("(concat %s ((_ extract %d 0) %s) %s)",
                        Number(words.width - (2 * kInWord), 0), kInWord - 1,
                        Name(address), Number(kInWord, 0));
    return words;
  }

  static std::string LoadOfWords(const Term &term) {
    Words words = WordsAt(term.arguments[0], term.arguments[1], term.width);
    return absl::StrFormat("((_ extract %d 0) (bvlshr %s %s))", term.width - 1,
                           words.both, words.before);
  }

  static std::string StoreOfWords(const Term &term) {
    TermRef value = term.arguments[2];
    Words words = WordsAt(term.arguments[0], term.arguments[1], value->width);
    int rest = words.width - value->width;
    std::string kept = absl::StrFormat(
        "(bvand %s (bvnot (bvshl (concat %s %s) %s)))", words.both,
        Number(rest, 0), Number(value->width, MostOf(value->width)),
        words.before);
    std::string added =
        absl::StrFormat("(bvshl (concat %s %s) %s)", Number(rest, 0),
                        Name(value), words.before);
    std::string stored = absl::StrFormat("(store %s %s ((_ extract 63 0) n))",
                                         Name(term.arguments[0]), words.first);
    if (!words.second.empty()) {
      stored = absl::StrFormat("(store %s %s ((_ extract 127 64) n))", stored,
                               words.second);
    }
    return absl::StrFormat("(let ((n (bvor %s %s))) %s)", kept, added, stored);
  }

  void Write(TermRef term) {
    if (IsConstant(term)) return;
    if (term->op == Op::kSymbol) {
      absl::StrAppendFormat(&out_, "(declare-const t%d (_ BitVec %d)) ; %s\n",
                            term->id, term->width, term->name);
      if (ExtentOf(term).has_value()) variables_.push_back(term);
      return;
    }
    if (term->op == Op::kAnyMemory) {
      absl::StrAppendFormat(&out_, "(declare-const t%d %s) ; %s\n", term->id,
                            MemorySort(CellOf(term)), term->name);
      return;
    }
    if (term->op == Op::kTable) {
      WriteTable(term);
      return;
    }
    if (term->op == Op::kApply) {
      WriteApply(term);
      return;
    }
    if (WriteDivision(term)) return;
    std::string sort = term->width == 0
                           ? MemorySort(CellOf(term))
                           : absl::StrCat("(_ BitVec ", term->width, ")");
    absl::StrAppendFormat(&out_, "(define-fun t%d () %s %s)\n", term->id, sort,
                          Body(term));
  }

  // Writes a division by a number as what it means, and says whether it did:
  // `a` is `quotient` * `b` + `rest`, in so many bits that nothing wraps, and
  // the rest is less than `b`, with the sign of `a`. No other two are so. The
  // solver looks at a division of its own bit by bit, and rarely finds that.
  // By a power of 2 it only drops bits, so that is left to it, as is 0.
  bool WriteDivision(TermRef term) {
    bool is_signed =
        term->op == Op::kSignedDivide || term->op == Op::kSignedRemainder;
    bool is_quotient =
        term->op == Op::kSignedDivide || term->op == Op::kUnsignedDivide;
    if (!is_signed && !is_quotient && term->op != Op::kUnsignedRemainder) {
      return false;
    }
    TermRef by = term->arguments[1];
    int width = term->width;
    // A signed one is not less than 0 then.
    uint64_t most = MostOf(is_signed ? width - 1 : width);
    if (!IsConstant(by) || by->value > most) return false;
    bool is_0_or_power = (by->value & (by->value - 1)) == 0;
    if (is_0_or_power) return false;
    TermRef divided = term->arguments[0];
    auto [found, is_new] = divisions_.try_emplace(
        std::tuple(divided, by->value, is_signed), term->id);
    std::string quotient = absl::StrCat("q", found->second);
    std::string rest = absl::StrCat("r", found->second);
    if (is_new) {
      SayDivision(Name(divided), by, is_signed, quotient, rest);
    }
    absl::StrAppendFormat(&out_, "(define-fun t%d () (_ BitVec %d) %s)\n",
                          term->id, width, is_quotient ? quotient : rest);
    return true;
  }

  void SayDivision(std::string_view a, TermRef by, bool is_signed,
                   std::string_view quotient, std::string_view rest) {
    int width = by->width;
    int more = std::bit_width(by->value) + 1;
    auto wide = [&](std::string_view number) {
      return absl::StrFormat("((_ %s_extend %d) %s)",
                             is_signed ? "sign" : "zero", more, number);
    };
    absl::StrAppendFormat(&out_,
                          "(declare-const %s (_ BitVec %d))\n"
                          "(declare-const %s (_ BitVec %d))\n"
                          "(assert (= %s (bvadd (bvmul %s %s) %s)))\n",
                          quotient, width, rest, width, wide(a), wide(quotient),
                          Number(width + more, by->value), wide(rest));
    std::string b = Name(by);
    if (!is_signed) {
      absl::StrAppendFormat(&out_, "(assert (bvult %s %s))\n", rest, b);
      return;
    }
    std::string zero = Number(width, 0);
    // Negated, the least number stays as it is, and is large without a sign.
    absl::StrAppendFormat(&out_,
                          "(assert (ite (bvslt %s %s) "
                          "(and (bvsle %s %s) (bvult (bvneg %s) %s)) "
                          "(and (bvsge %s %s) (bvslt %s %s))))\n",
                          a, zero, rest, zero, rest, b, rest, zero, rest, b);
  }

  // A function of the solver has the name and the widths, and is any one.
  void WriteApply(TermRef term) {
    std::string sorts;
    std::string arguments;
    for (TermRef argument : term->arguments) {
      absl::StrAppendFormat(&sorts, " (_ BitVec %d)", argument->width);
      absl::StrAppend(&arguments, " ", Name(argument));
    }
    auto [function, is_new] =
        functions_.emplace(absl::StrCat(term->name, sorts, " to ", term->width),
                           functions_.size());
    if (is_new) {
      absl::StrAppendFormat(&out_, "(declare-fun f%d (%s) (_ BitVec %d))\n",
                            function->second, sorts, term->width);
    }
    absl::StrAppendFormat(&out_, "(define-fun t%d () (_ BitVec %d) (f%d%s))\n",
                          term->id, term->width, function->second, arguments);
  }

  void WriteTable(TermRef term) {
    const std::vector<uint8_t> &bytes = tables_[term->value];
    absl::StrAppendFormat(&out_, "(declare-const t%d %s)\n", term->id,
                          MemorySort(0));
    for (size_t i = 0; i < bytes.size(); ++i) {
      absl::StrAppendFormat(&out_, "(assert (= (select t%d %s) %s))\n",
                            term->id, Number(kAddress, i),
                            Number(kByte, bytes[i]));
    }
  }

  // What `term` is a function of, if that is one term.
  static TermRef Subject(TermRef term ABSL_ATTRIBUTE_LIFETIME_BOUND) {
    for (;;) {
      if (term->op == Op::kLoad) return term;
      TermRef only = term;
      for (TermRef argument : term->arguments) {
        if (IsConstant(argument) || argument == only) continue;
        if (only != term) return term;
        only = argument;
      }
      if (only == term) return term;
      term = only;
    }
  }

  // The parts of a sum, with those of one subject side by side. Of many
  // numbers of which only one is not 0, a sum is then known to be small as
  // soon as it is made, for which the solver takes a minute otherwise.
  static std::vector<size_t> BySubject(const Term &sum) {
    std::vector<std::pair<int, size_t>> order;
    order.reserve(sum.arguments.size());
    for (size_t i = 0; i < sum.arguments.size(); ++i) {
      order.emplace_back(Subject(sum.arguments[i])->id, i);
    }
    absl::c_sort(order);
    std::vector<size_t> parts;
    parts.reserve(order.size());
    for (auto [subject, i] : order) parts.push_back(i);
    return parts;
  }

  static std::string SumOf(const Term &term) {
    std::string sum = Number(term.width, term.value);
    for (size_t i : BySubject(term)) {
      std::string part = Name(term.arguments[i]);
      if (term.coefficients[i] != 1) {
        part = absl::StrFormat("(bvmul %s %s)",
                               Number(term.width, term.coefficients[i]), part);
      }
      sum = absl::StrFormat("(bvadd %s %s)", sum, part);
    }
    return sum;
  }

  std::string LoadBody(const Term &term) const {
    if (CellOf(term.arguments[0]) != 0) {
      return absl::StrFormat("(select %s %s)", Name(term.arguments[0]),
                             Name(term.arguments[1]));
    }
    if (has_words_) return LoadOfWords(term);
    std::string bytes;
    for (int i = (term.width / kByte) - 1; i >= 0; --i) {
      absl::StrAppendFormat(&bytes, " (select %s (bvadd %s %s))",
                            Name(term.arguments[0]), Name(term.arguments[1]),
                            Number(kAddress, static_cast<uint64_t>(i)));
    }
    return term.width == kByte ? bytes.substr(1)
                               : absl::StrCat("(concat", bytes, ")");
  }

  std::string StoreBody(const Term &term) const {
    if (CellOf(&term) != 0) {
      return absl::StrFormat("(store %s %s %s)", Name(term.arguments[0]),
                             Name(term.arguments[1]), Name(term.arguments[2]));
    }
    if (has_words_) return StoreOfWords(term);
    std::string memory = Name(term.arguments[0]);
    TermRef value = term.arguments[2];
    for (int i = 0; i < value->width / kByte; ++i) {
      memory = absl::StrFormat(
          "(store %s (bvadd %s %s) ((_ extract %d %d) %s))", memory,
          Name(term.arguments[1]), Number(kAddress, static_cast<uint64_t>(i)),
          (i * kByte) + kByte - 1, i * kByte, Name(term.arguments[2]));
    }
    return memory;
  }

  // The solver has the highest bits first.
  static std::string ConcatBody(const Term &term) {
    std::string parts;
    for (TermRef part : term.arguments) {
      parts = absl::StrCat(" ", Name(part), parts);
    }
    return absl::StrCat("(concat", parts, ")");
  }

  std::string Body(TermRef term) const {
    auto argument = [term](size_t i) { return Name(term->arguments[i]); };
    if (term->op == Op::kLinear) {
      return SumOf(*term);
    }
    if (term->op == Op::kEqual || term->op == Op::kUnsignedLess ||
        term->op == Op::kSignedLess) {
      return absl::StrFormat("(ite (%s %s %s) (_ bv1 1) (_ bv0 1))",
                             NameOf(term->op), argument(0), argument(1));
    }
    if (term->op == Op::kChoose) {
      return absl::StrFormat("(ite (= %s (_ bv1 1)) %s %s)", argument(0),
                             argument(1), argument(2));
    }
    if (term->op == Op::kZeroExtend || term->op == Op::kSignExtend) {
      return absl::StrFormat(
          "((_ %s %d) %s)",
          term->op == Op::kZeroExtend ? "zero_extend" : "sign_extend",
          term->width - term->arguments[0]->width, argument(0));
    }
    if (term->op == Op::kExtract) {
      return absl::StrFormat("((_ extract %d %d) %s)",
                             static_cast<int>(term->value) + term->width - 1,
                             term->value, argument(0));
    }
    if (term->op == Op::kConcat) return ConcatBody(*term);
    if (term->op == Op::kLoad) return LoadBody(*term);
    if (term->op == Op::kStore) return StoreBody(*term);
    if (term->op == Op::kFill) {
      return absl::StrFormat(
          "(lambda ((a (_ BitVec 64))) (ite (bvult (bvsub a %s) %s) %s "
          "(select %s a)))",
          argument(1), argument(2), argument(kFillNumber), argument(0));
    }
    if (term->op == Op::kCopy) {
      return absl::StrFormat(
          "(lambda ((a (_ BitVec 64))) (ite (bvult (bvsub a %s) %s) (select "
          "%s (bvadd %s (bvsub a %s))) (select %s a)))",
          argument(1), argument(kReadSize), argument(kReadMemory),
          argument(kReadAddress), argument(1), argument(0));
    }
    return absl::StrFormat("(%s %s %s)", NameOf(term->op), argument(0),
                           argument(1));
  }

  std::string &out_;
  std::span<const std::vector<uint8_t>> tables_;
  bool has_words_;
  absl::flat_hash_set<TermRef> done_;
  std::vector<TermRef> variables_;  // of the stack
  absl::flat_hash_map<std::string, size_t> functions_;
  // By what is divided, by what, and whether both are signed: the first term.
  absl::flat_hash_map<std::tuple<TermRef, uint64_t, bool>, int> divisions_;
};

}  // namespace

namespace {

// What Text gives of a sum.
std::string TextOfSum(TermRef term, int depth) {
  std::string sum;
  for (size_t i = 0; i < term->arguments.size(); ++i) {
    int64_t factor = SignedBits(term->coefficients[i], term->width);
    absl::StrAppend(&sum, i == 0 ? "" : " + ",
                    factor == 1 ? "" : absl::StrCat(factor, "*"),
                    Text(term->arguments[i], depth - 1));
  }
  if (term->value != 0) {
    absl::StrAppend(&sum, " + ", SignedBits(term->value, term->width));
  }
  return absl::StrCat("(", sum, ")");
}

}  // namespace

std::string Text(TermRef term, int depth) {
  if (term->op == Op::kConstant) {
    return absl::StrCat(SignedBits(term->value, term->width));
  }
  if (term->op == Op::kSymbol || term->op == Op::kAnyMemory) {
    return term->name;
  }
  if (term->op == Op::kTable) {
    return absl::StrCat("table", term->value);
  }
  if (depth == 0) return "...";
  if (term->op == Op::kLinear) return TextOfSum(term, depth);
  std::string text = absl::StrCat(
      term->op == Op::kApply ? term->name : NameOf(term->op), term->width, "(");
  for (size_t i = 0; i < term->arguments.size(); ++i) {
    absl::StrAppend(&text, i == 0 ? "" : ", ",
                    Text(term->arguments[i], depth - 1));
  }
  return absl::StrCat(text, ")");
}

namespace {

// What Most gives of a sum.
uint64_t MostOfSum(std::span<const TermRef> facts, const Term &term) {
  uint64_t most = MostOf(term.width);
  absl::uint128 sum = term.value;
  for (size_t i = 0; i < term.arguments.size(); ++i) {
    sum += absl::uint128(term.coefficients[i]) * Most(facts, term.arguments[i]);
    if (sum > most) return most;
  }
  return static_cast<uint64_t>(sum);
}

// What Most gives of the first number of a choice, which is chosen only where
// its condition holds.
uint64_t MostWhereChosen(std::span<const TermRef> facts, const Term &choice) {
  std::vector<TermRef> where(facts.begin(), facts.end());
  where.push_back(choice.arguments[0]);
  return Most(where, choice.arguments[1]);
}

// What Most gives by what `term` is made of.
uint64_t MostOfParts(std::span<const TermRef> facts, TermRef term) {
  uint64_t most = MostOf(term->width);
  auto of = [&](size_t i) { return Most(facts, term->arguments[i]); };
  if (term->op == Op::kChoose) {
    return std::max(MostWhereChosen(facts, *term), of(2));
  }
  if (term->op == Op::kZeroExtend) {
    return of(0);
  }
  if (term->op == Op::kSignExtend) {
    // Without a sign bit it is the same number.
    if (uint64_t inner = of(0);
        inner <= MostOf(term->arguments[0]->width - 1)) {
      return inner;
    }
    return most;
  }
  if (term->op == Op::kLinear) {
    return MostOfSum(facts, *term);
  }
  if (term->op == Op::kShiftRight) {
    if (IsConstant(term->arguments[1]) &&
        std::cmp_less(term->arguments[1]->value, term->width)) {
      return of(0) >> term->arguments[1]->value;
    }
    return most;
  }
  return most;
}

}  // namespace

uint64_t Most(std::span<const TermRef> facts, TermRef term) {
  if (IsConstant(term)) return term->value;
  uint64_t most = MostOfParts(facts, term);
  for (TermRef fact : facts) {
    // Not (number < term), or term < number.
    bool is_not = fact->op == Op::kXor && IsTrue(fact->arguments[1]);
    TermRef less = is_not ? fact->arguments[0] : fact;
    if (less->op != Op::kUnsignedLess && less->op != Op::kSignedLess) continue;
    TermRef limit = less->arguments[is_not ? 0 : 1];
    TermRef bounded = less->arguments[is_not ? 1 : 0];
    if (!IsConstant(limit) || (!is_not && limit->value == 0)) continue;
    bool is_wider =
        bounded->op == Op::kZeroExtend && bounded->arguments[0] == term;
    // A wider number has no sign bit, so if this has none either, both ways to
    // compare do the same.
    if (is_wider ? less->op == Op::kUnsignedLess ||
                       limit->value <= MostOf(bounded->width - 1)
                 : less->op == Op::kUnsignedLess && bounded == term) {
      most = std::min(most, is_not ? limit->value : limit->value - 1);
    }
  }
  return most;
}

namespace {

// `term` is no less than this, without a sign, if it is no more than what its
// width holds.
uint64_t Least(TermRef term) { return IsConstant(term) ? term->value : 0; }

// The least and the most that a sum may be if its parts do not wrap, and the
// parts that are taken away have a sign.
std::optional<std::pair<absl::int128, absl::int128>> RangeOf(
    std::span<const TermRef> facts, TermRef sum) {
  absl::int128 constant = SignedBits(sum->value, sum->width);
  std::pair<absl::int128, absl::int128> range(constant, constant);
  if (IsConstant(sum)) return range;
  if (sum->op != Op::kLinear) return std::nullopt;
  for (size_t i = 0; i < sum->arguments.size(); ++i) {
    uint64_t most = Most(facts, sum->arguments[i]);
    int64_t times = SignedBits(sum->coefficients[i], sum->width);
    // chosen: so that nothing below wraps either.
    constexpr int kHalf = 32;
    if (most > MostOf(kHalf) || times != static_cast<int32_t>(times)) {
      return std::nullopt;
    }
    absl::int128 part = absl::int128(times) * most;
    (times < 0 ? range.first : range.second) += part;
  }
  return range;
}

// Whether some fact says that a number near `more`, such as how far one array
// is from another, is so large that `more` is no less than `less`, a constant.
bool IsFar(Terms &terms, std::span<const TermRef> facts, uint64_t less,
           TermRef more) {
  // The number that is no less than the constant by `fact`.
  auto far_by =
      [](TermRef fact) -> std::optional<std::pair<TermRef, uint64_t>> {
    if (fact->op != Op::kXor || !IsTrue(fact->arguments[1])) {
      return std::nullopt;
    }
    TermRef compared = fact->arguments[0];
    if (compared->op != Op::kUnsignedLess ||
        !IsConstant(compared->arguments[1])) {
      return std::nullopt;
    }
    return std::pair(compared->arguments[0], compared->arguments[1]->value);
  };
  absl::int128 all = MostOf(more->width);
  for (TermRef fact : facts) {
    auto far = far_by(fact);
    if (!far.has_value() || far->first->width != more->width) continue;
    auto [number, least] = *far;
    auto range = RangeOf(facts, terms.Subtract(more, number));
    if (!range.has_value() || least + range->first < less) continue;
    absl::int128 most = Most(facts, number);
    // And as far on the other side.
    TermRef other = terms.Subtract(terms.Constant(number->width, 0), number);
    for (TermRef other_fact : facts) {
      if (auto far_other = far_by(other_fact);
          far_other.has_value() && far_other->first == other) {
        most = std::min(most, all + 1 - far_other->second);
      }
    }
    if (most + range->second <= all) return true;
  }
  return false;
}

// Whether `less` is surely less than `more` without a sign, or, with
// `or_equal`, no more.
bool IsLess(Terms &terms, std::span<const TermRef> facts, TermRef less,
            TermRef more, bool or_equal) {
  uint64_t between = or_equal ? 0 : 1;
  uint64_t most = Most(facts, less);
  if (Least(more) >= between && most <= Least(more) - between) return true;
  if (or_equal && IsConstant(less) && IsFar(terms, facts, less->value, more)) {
    return true;
  }
  // More by what is no less than `between`, and does not wrap.
  TermRef difference = terms.Subtract(more, less);
  // A sum is no less than its constant only if it does not wrap either.
  bool is_more =
      between == 0 || Least(difference) >= between ||
      (difference->op == Op::kLinear && difference->value >= between &&
       MostOfSum(facts, *difference) < MostOf(difference->width));
  return is_more && Most(facts, difference) <=
                        MostOf(less->width) - std::max(most, between);
}

}  // namespace

bool FollowsFromSizes(Terms &terms, std::span<const TermRef> facts,
                      TermRef goal) {
  if (goal->width != 1) return false;
  if (goal->op == Op::kAnd) {
    return absl::c_all_of(goal->arguments, [&](TermRef part) {
      return FollowsFromSizes(terms, facts, part);
    });
  }
  if (goal->op == Op::kOr) {
    return absl::c_any_of(goal->arguments, [&](TermRef part) {
      return FollowsFromSizes(terms, facts, part);
    });
  }
  bool is_not = goal->op == Op::kXor && IsTrue(goal->arguments[1]);
  TermRef less = is_not ? goal->arguments[0] : goal;
  if (less->op != Op::kUnsignedLess && less->op != Op::kSignedLess) {
    return false;
  }
  TermRef a = less->arguments[0];
  TermRef b = less->arguments[1];
  if (less->op == Op::kSignedLess) {
    // Without a sign bit both ways to compare do the same.
    uint64_t most = MostOf(a->width - 1);
    if (Most(facts, a) > most || Most(facts, b) > most) return false;
  }
  if (a->op == Op::kZeroExtend && b->op == Op::kZeroExtend) {
    a = a->arguments[0];
    b = b->arguments[0];
    int width = std::max(a->width, b->width);
    a = terms.ZeroExtend(a, width);
    b = terms.ZeroExtend(b, width);
  }
  return is_not ? IsLess(terms, facts, b, a, true)
                : IsLess(terms, facts, a, b, false);
}

namespace {

// Whether SumWriter says what `term` is made of. No number that is compared or
// made wider is of more than kAddress bits: Terms does that by words.
bool IsOfSums(TermRef term) {
  if (term->op == Op::kLinear) {
    return term->width > 1 && term->width <= kAddress;
  }
  if (term->op == Op::kAnd || term->op == Op::kOr || term->op == Op::kXor) {
    return term->width == 1;
  }
  // A memory is any number, too, so that equal ones are the same.
  constexpr std::array kOthers = {Op::kEqual,      Op::kUnsignedLess,
                                  Op::kSignedLess, Op::kZeroExtend,
                                  Op::kSignExtend, Op::kChoose};
  return absl::c_linear_search(kOthers, term->op);
}

// What SumWriter writes before `term`. What is read may be any number, but
// where it is read is told.
std::span<const TermRef> PartsToldOf(
    TermRef term ABSL_ATTRIBUTE_LIFETIME_BOUND) {
  if (term->op == Op::kLoad) return std::span(term->arguments).subspan(1);
  if (IsOfSums(term)) return term->arguments;
  return {};
}

// Writes terms as whole numbers from 0 on, and one bit as true or false.
class SumWriter {
 public:
  explicit SumWriter(std::string &out ABSL_ATTRIBUTE_LIFETIME_BOUND)
      : out_(out) {}

  // Defines `term` and all that it is made of, as far as that is told.
  void Define(TermRef root) {
    std::vector<TermRef> open = {root};
    while (!open.empty()) {
      TermRef term = open.back();
      if (done_.contains(term)) {
        open.pop_back();
        continue;
      }
      size_t before = open.size();
      absl::c_copy_if(
          PartsToldOf(term), std::back_inserter(open),
          [&](TermRef argument) { return !done_.contains(argument); });
      if (open.size() != before) continue;
      open.pop_back();
      done_.insert(term);
      Write(term);
    }
  }

  // As SmtWriter does: each is somewhere, and no two in one place.
  void PlaceVariables() {
    absl::c_sort(variables_,
                 [](TermRef a, TermRef b) { return a->id < b->id; });
    auto end_of = [](TermRef variable) {
      return absl::StrFormat("(+ %s %d)", Name(variable),
                             ExtentOf(variable).value_or(Extent{}).size);
    };
    for (size_t i = 0; i < variables_.size(); ++i) {
      TermRef variable = variables_[i];
      absl::StrAppendFormat(&out_, "(assert (and (< 0 %s) (< %s %s)))\n",
                            Name(variable), end_of(variable), Power(kAddress));
      for (TermRef other : std::span(variables_).first(i)) {
        absl::StrAppendFormat(&out_, "(assert (or (<= %s %s) (<= %s %s)))\n",
                              end_of(variable), Name(other), end_of(other),
                              Name(variable));
      }
    }
  }

  static std::string Name(TermRef term) {
    if (!IsConstant(term)) return absl::StrCat("t", term->id);
    if (term->width == 1) return term->value == 1 ? "true" : "false";
    return absl::StrCat(term->value);
  }

 private:
  // 2 to the `width`, however wide: a bound that is too low proves anything.
  // Z3 has `^`, but takes longer with it, and knows no number above 2^64 of it.
  static std::string Power(int width) {
    // source: Z3 reads numbers in decimal.
    constexpr int kBase = 10;
    std::string digits = "1";  // the last one first
    for (int i = 0; i < width; ++i) {
      int carry = 0;
      for (char &digit : digits) {
        int twice = (2 * (digit - '0')) + carry;
        digit = static_cast<char>('0' + (twice % kBase));
        carry = twice / kBase;
      }
      if (carry != 0) digits.push_back('1');
    }
    return {digits.rbegin(), digits.rend()};
  }

  static std::string NumberOf(TermRef term) {
    return term->width == 1 ? absl::StrFormat("(ite %s 1 0)", Name(term))
                            : Name(term);
  }

  // `term` as `width` bits have it in two's complement, or in no bits at all.
  static std::string WithSign(TermRef term, std::string_view power) {
    return absl::StrFormat("(ite (< %s %s) %s (+ %s (- %s %s)))",
                           NumberOf(term), Power(term->width - 1),
                           NumberOf(term), NumberOf(term), power,
                           Power(term->width));
  }

  // Any number of its width, or any at all for a memory, which has none.
  void Declare(TermRef term) {
    if (term->width == 1) {
      absl::StrAppendFormat(&out_, "(declare-const t%d Bool)", term->id);
    } else {
      absl::StrAppendFormat(&out_, "(declare-const t%d Int)(assert (<= 0 t%d))",
                            term->id, term->id);
    }
    if (term->width > 1) {
      absl::StrAppendFormat(&out_, "(assert (< t%d %s))", term->id,
                            Power(term->width));
    }
    absl::StrAppend(&out_, term->name.empty() ? "" : " ; ", term->name, "\n");
  }

  // The sum is as many times 2 to the width too large as it wraps.
  void WriteSum(TermRef term) {
    Declare(term);
    std::string sum = absl::StrCat(term->value);
    for (size_t i = 0; i < term->arguments.size(); ++i) {
      absl::StrAppendFormat(
          &sum, " (* %s %s)",
          Signed(SignedBits(term->coefficients[i], term->width)),
          Name(term->arguments[i]));
    }
    absl::StrAppendFormat(&out_,
                          "(declare-const w%d Int)\n"
                          "(assert (= (+ t%d (* %s w%d)) (+ %s)))\n",
                          term->id, term->id, Power(term->width), term->id,
                          sum);
  }

  static std::string Signed(int64_t number) {
    if (number >= 0) return absl::StrCat(number);
    return absl::StrFormat("(- %d)", -absl::int128{number});
  }

  void Write(TermRef term) {
    if (IsConstant(term)) return;
    if (!IsOfSums(term)) {
      Declare(term);
      if (ExtentOf(term).has_value()) variables_.push_back(term);
      if (term->op == Op::kLoad) SayWhereItIsSame(term);
      return;
    }
    if (term->op == Op::kLinear) {
      WriteSum(term);
      return;
    }
    absl::StrAppendFormat(&out_, "(define-fun t%d () %s %s)\n", term->id,
                          term->width == 1 ? "Bool" : "Int", Body(term));
  }

  // What is read twice of one memory, in one place, is the same.
  void SayWhereItIsSame(TermRef load) {
    std::vector<TermRef> &others =
        loads_[std::pair(load->arguments[0], load->width)];
    for (TermRef other : others) {
      absl::StrAppendFormat(&out_, "(assert (=> (= %s %s) (= %s %s)))\n",
                            Name(load->arguments[1]), Name(other->arguments[1]),
                            Name(load), Name(other));
    }
    others.push_back(load);
  }

  static std::string Body(TermRef term) {
    TermRef first = term->arguments[0];
    if (term->op == Op::kZeroExtend) return NumberOf(first);
    if (term->op == Op::kSignExtend) return WithSign(first, Power(term->width));
    if (term->op == Op::kSignedLess) {
      return absl::StrFormat("(< %s %s)", WithSign(first, "0"),
                             WithSign(term->arguments[1], "0"));
    }
    if (term->op == Op::kUnsignedLess) {
      return absl::StrFormat("(< %s %s)", NumberOf(first),
                             NumberOf(term->arguments[1]));
    }
    std::string body = absl::StrCat("(", NameIn(term->op));
    for (TermRef argument : term->arguments) {
      absl::StrAppend(&body, " ", Name(argument));
    }
    return absl::StrCat(body, ")");
  }

  static std::string_view NameIn(Op op) {
    if (op == Op::kAnd) return "and";
    if (op == Op::kOr) return "or";
    if (op == Op::kXor) return "xor";
    return op == Op::kEqual ? "=" : "ite";
  }

  std::string &out_;
  absl::flat_hash_set<TermRef> done_;
  std::vector<TermRef> variables_;
  // By the memory, and by how many bits are read.
  absl::flat_hash_map<std::pair<TermRef, int>, std::vector<TermRef>> loads_;
};

}  // namespace

std::string QuestionOfSums(std::span<const TermRef> facts, TermRef goal) {
  std::string out;
  SumWriter writer(out);
  for (TermRef fact : facts) {
    writer.Define(fact);
    absl::StrAppendFormat(&out, "(assert %s)\n", SumWriter::Name(fact));
  }
  writer.Define(goal);
  writer.PlaceVariables();
  absl::StrAppendFormat(&out, "(assert (not %s))\n(check-sat)\n",
                        SumWriter::Name(goal));
  return out;
}

bool HasSum(TermRef goal) {
  std::vector<TermRef> open = {goal};
  absl::flat_hash_set<TermRef> seen;
  while (!open.empty()) {
    TermRef term = open.back();
    open.pop_back();
    if (!seen.insert(term).second) continue;
    if (term->op == Op::kLinear && IsOfSums(term)) return true;
    absl::c_copy(PartsToldOf(term), std::back_inserter(open));
  }
  return false;
}

std::vector<TermRef> NumbersOfSums(TermRef term) {
  std::vector<TermRef> numbers;
  std::vector<TermRef> open = {term};
  absl::flat_hash_set<TermRef> seen;
  while (!open.empty()) {
    TermRef at = open.back();
    open.pop_back();
    if (!seen.insert(at).second || IsConstant(at)) continue;
    if (IsOfSums(at)) {
      absl::c_copy(at->arguments, std::back_inserter(open));
    } else {
      numbers.push_back(at);
    }
  }
  absl::c_sort(numbers, [](TermRef a, TermRef b) { return a->id < b->id; });
  return numbers;
}

std::string Question(std::span<const TermRef> facts, TermRef goal,
                     std::span<const std::vector<uint8_t>> tables,
                     std::span<const TermRef> unknown) {
  std::string out;
  std::vector<TermRef> all(facts.begin(), facts.end());
  all.push_back(goal);
  SmtWriter writer(out, tables, HasOnlyWords(all));
  for (TermRef term : unknown) writer.Declare(term);
  for (TermRef fact : facts) {
    writer.Define(fact);
    absl::StrAppendFormat(&out, "(assert (= %s (_ bv1 1)))\n",
                          SmtWriter::Name(fact));
  }
  writer.Define(goal);
  writer.PlaceVariables();
  absl::StrAppendFormat(&out, "(assert (= %s (_ bv0 1)))\n(check-sat)\n",
                        SmtWriter::Name(goal));
  return out;
}

// NOLINTEND(misc-no-recursion)

}  // namespace bedrock
