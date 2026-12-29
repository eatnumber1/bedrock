// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/equivalence/machine.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <numeric>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/no_destructor.h"
#include "absl/base/nullability.h"
#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/container/fixed_array.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/strip.h"
#include "bedrock/equivalence/ir.h"
#include "bedrock/equivalence/program.h"
#include "bedrock/equivalence/term.h"
#include "bedrock/status.h"

namespace bedrock {

namespace {

// Whether a function is one of LLVM's language that the comparison has to know.
// The others both versions have to call alike, as a function outside: to stop,
// to clear registers of the processor, and to read the arguments past those
// that a function names, which its callers pass alike.
bool IsIntrinsic(std::string_view name) {
  static const absl::NoDestructor<absl::btree_set<std::string_view>> kOutside(
      {"llvm.trap", "llvm.x86.avx.vzeroupper", "llvm.va_start.p0",
       "llvm.va_copy.p0", "llvm.va_end.p0"});
  return name.starts_with("llvm.") && !kOutside->contains(name);
}

// source: C's char on every target of ours, 8 bits.
constexpr int kByte = 8;
// source: the System V ABI of x86-64: an address has 64 bits.
constexpr int kAddress = 64;
// chosen: enough of a name to know it by.
constexpr size_t kMostShown = 60;
// chosen: after so many blocks, the solver is asked whether an input takes the
// way at all, which could be a loop without an end otherwise.
constexpr int kBlocksUntilAsked = 32;
// chosen: more blocks than a loop of a constant length has in what was
// compared so far. A way that goes on beyond it is in a loop that the two
// versions do not share.
constexpr int kMostBlocks = 1000;
// chosen: far more than one takes that has two nested loops.
constexpr int kMostBlocksOfPredicate = 1'000'000;

// That LLVM keeps such a number in as many bytes as SizeOf has. A bit-field of
// three bytes is not what a number of four is. One bit is a byte of 0 or 1.
absl::Status IsWhole(int bits) {
  if (bits == 1) return absl::OkStatus();
  if (bits >= kByte && std::has_single_bit(static_cast<unsigned>(bits))) {
    return absl::OkStatus();
  }
  return UnimplementedErrorBuilder()
         << "an integer of " << bits << " bits in memory";
}

// A number that `term` is a multiple of, if none of its sums wraps.
// NOLINTBEGIN(misc-no-recursion): it goes as deep as terms are in terms.
uint64_t FactorOf(TermRef term) {
  if (IsConstant(term)) return term->value;
  if (term->op == Op::kZeroExtend) return FactorOf(term->arguments[0]);
  uint64_t factor = 1;
  if (term->op == Op::kMultiply) {
    for (TermRef part : term->arguments) factor *= FactorOf(part);
  } else if (term->op == Op::kLinear) {
    factor = term->value;
    for (size_t i = 0; i < term->arguments.size(); ++i) {
      factor = std::gcd(factor,
                        term->coefficients[i] * FactorOf(term->arguments[i]));
    }
  }
  return factor;
}
// NOLINTEND(misc-no-recursion)

}  // namespace

Oracle::~Oracle() = default;

std::string Runner::LocalName(size_t frame, std::string_view name) {
  return absl::StrCat("&", frame, ":", name);
}

Machine Runner::Enter(Version version, const Function &function,
                      std::span<const TermRef> arguments, TermRef memory,
                      std::vector<TermRef> fields) {
  Machine machine = {.version = version,
                     .frames = {{.function = &function}},
                     .memory = memory,
                     .fields = std::move(fields)};
  for (size_t i = 0; i < arguments.size(); ++i) {
    machine.frames[0].registers.insert_or_assign(function.parameters[i].name,
                                                 arguments[i]);
  }
  return machine;
}

// NOLINTBEGIN(misc-no-recursion): it goes as deep as terms are in terms.
void Runner::Assume(Path &path, TermRef condition, bool value) {
  if (IsConstant(condition)) {
    if ((condition->value != 0) != value) {
      path.facts.push_back(terms_.Bool(false));
    }
    return;
  }
  if (condition->op == Op::kXor && IsTrue(condition->arguments[1])) {
    Assume(path, condition->arguments[0], !value);
    return;
  }
  if ((condition->op == Op::kAnd && value) ||
      (condition->op == Op::kOr && !value)) {
    Assume(path, condition->arguments[0], value);
    Assume(path, condition->arguments[1], value);
    return;
  }
  if (!path.known.emplace(condition, value).second) return;
  path.facts.push_back(value ? condition : terms_.Not(condition));
  if (condition->op == Op::kEqual && value &&
      IsConstant(condition->arguments[1])) {
    path.numbers.emplace(condition->arguments[0], condition->arguments[1]);
  }
}
// NOLINTEND(misc-no-recursion)

// NOLINTBEGIN(misc-no-recursion): it goes as deep as terms are in terms.
std::optional<bool> Runner::Decide(const Path &path, TermRef condition) const {
  if (IsConstant(condition)) return condition->value != 0;
  if (auto found = path.known.find(condition); found != path.known.end()) {
    return found->second;
  }
  if (condition->op == Op::kXor && IsTrue(condition->arguments[1])) {
    std::optional<bool> inner = Decide(path, condition->arguments[0]);
    if (inner.has_value()) return !*inner;
    return std::nullopt;
  }
  if (condition->op == Op::kEqual && IsConstant(condition->arguments[1])) {
    auto found = path.numbers.find(condition->arguments[0]);
    if (found != path.numbers.end()) {
      return found->second == condition->arguments[1];
    }
  }
  return std::nullopt;
}
// NOLINTEND(misc-no-recursion)

std::string Runner::Place(const Machine &machine) {
  std::string place;
  for (size_t i = 0; i < machine.frames.size(); ++i) {
    const Frame &frame = machine.frames[i];
    absl::StrAppend(&place, i == 0 ? "" : " > ", frame.function->name, "/",
                    frame.function->blocks[frame.block].name);
    if (i + 1 < machine.frames.size()) absl::StrAppend(&place, "#", frame.next);
  }
  return place;
}

const absl::btree_set<std::string> &Runner::Live(const Function &function,
                                                 size_t block) {
  std::vector<absl::btree_set<std::string>> &live = live_[&function];
  if (!live.empty()) return live[block];
  size_t count = function.blocks.size();
  live.resize(count);
  absl::FixedArray<absl::btree_set<std::string>> sets(count);
  // What a block reads for the phis of the next one.
  absl::FixedArray<absl::btree_set<std::string>> passed(count);
  auto end_of = [&](size_t i) -> const Instruction & {
    return function.blocks[i].instructions.back();
  };
  for (size_t i = 0; i < count; ++i) {
    for (const Instruction &instruction : function.blocks[i].instructions) {
      for (size_t j = 0; j < instruction.operands.size(); ++j) {
        const Value &operand = instruction.operands[j];
        if (operand.kind != Value::Kind::kRegister) continue;
        if (instruction.code == Code::kPhi) {
          passed[function.block_index.at(instruction.labels[j])].insert(
              operand.name);
        } else if (!sets[i].contains(operand.name)) {
          live[i].insert(operand.name);
        }
      }
      if (instruction.callee.kind == Value::Kind::kRegister &&
          !sets[i].contains(instruction.callee.name)) {
        live[i].insert(instruction.callee.name);
      }
      if (!instruction.result.empty()) sets[i].insert(instruction.result);
    }
  }
  bool changed = true;
  while (changed) {
    changed = false;
    for (size_t i = count; i-- > 0;) {
      absl::btree_set<std::string> after = passed[i];
      const Instruction &end = end_of(i);
      if (end.code == Code::kBranch || end.code == Code::kSwitch) {
        for (const std::string &label : end.labels) {
          const auto &of_next = live[function.block_index.at(label)];
          after.insert(of_next.begin(), of_next.end());
        }
      }
      for (const std::string &name : after) {
        if (!sets[i].contains(name) && live[i].insert(name).second) {
          changed = true;
        }
      }
    }
  }
  return live[block];
}

std::optional<Runner::Local> Runner::FindLocal(TermRef address) const {
  if (auto found = locals_.find(address); found != locals_.end()) {
    return Local{.frame = found->second.first,
                 .name = found->second.second,
                 .offset = terms_.Constant(kAddress, 0)};
  }
  if (address->op != Op::kLinear) return std::nullopt;
  for (size_t i = 0; i < address->arguments.size(); ++i) {
    auto found = locals_.find(address->arguments[i]);
    if (found == locals_.end()) continue;
    return Local{.frame = found->second.first,
                 .name = found->second.second,
                 .offset = terms_.Subtract(address, address->arguments[i])};
  }
  return std::nullopt;
}

// NOLINTBEGIN(misc-no-recursion): it goes as deep as the sum is made.
bool Runner::IsClosed(TermRef term) const {
  if (IsConstant(term)) return true;
  if (term->op == Op::kSymbol) {
    return term->name.starts_with('&') || term->name.starts_with('@');
  }
  return term->op == Op::kLinear &&
         absl::c_all_of(term->arguments,
                        [this](TermRef part) { return IsClosed(part); });
}
// NOLINTEND(misc-no-recursion)

// NOLINTNEXTLINE(misc-no-recursion): it goes as deep as the value is made.
TermRef Runner::Evaluate(const Machine &machine, const Value &value) {
  if (value.kind == Value::Kind::kRegister) {
    return machine.frames.back().registers.at(value.name);
  }
  if (value.kind == Value::Kind::kNumber) {
    if (value.type->bits > kAddress) {
      std::array halves = {terms_.Constant(kAddress, value.number),
                           terms_.Constant(kAddress, value.high)};
      return terms_.Concat(halves);
    }
    return terms_.Constant(value.type->bits, value.number);
  }
  if (value.kind == Value::Kind::kElements) {
    return terms_.Concat(EvaluateAll(machine, value.elements));
  }
  if (value.kind == Value::Kind::kGlobal) {
    const GlobalPlace *place = program_.FindGlobal(machine.version, value.name);
    return terms_.AddConstant(terms_.Symbol(kAddress, Known(place)->address),
                              value.number);
  }
  return terms_.FreshSymbol(WidthOf(Known(value.type)), kUndefined);
}

// NOLINTNEXTLINE(misc-no-recursion): it goes as deep as the values are made.
std::vector<TermRef> Runner::EvaluateAll(const Machine &machine,
                                         std::span<const Value> values) {
  std::vector<TermRef> all;
  all.reserve(values.size());
  for (const Value &value : values) all.push_back(Evaluate(machine, value));
  return all;
}

absl::Status Runner::Defined(Machine &machine, Path &path, std::string what,
                             std::vector<TermRef> operands,
                             const Term *absl_nullable condition) {
  if (condition != nullptr && IsTrue(Known(condition))) return absl::OkStatus();
  if (IsPredicate(machine)) return absl::OkStatus();
  if (machine.version == kBefore) {
    std::vector<std::vector<TermRef>> &done = path.done[what];
    if (!absl::c_linear_search(done, operands)) {
      done.push_back(std::move(operands));
    }
    if (condition != nullptr) Assume(path, Known(condition), true);
    return absl::OkStatus();
  }
  auto found = path.done.find(what);
  std::span<const std::vector<TermRef>> done;
  if (found != path.done.end()) done = found->second;
  if (absl::c_linear_search(done, operands)) return absl::OkStatus();
  if (condition != nullptr) {
    ASSIGN_OR_RETURN(bool holds, oracle_.Proves(path, Known(condition)));
    if (holds) return absl::OkStatus();
  }
  // The same as something that the old version did, if not written the same.
  for (const std::vector<TermRef> &others : done) {
    TermRef same = terms_.Bool(true);
    for (size_t i = 0; i < operands.size(); ++i) {
      if (others[i]->width != operands[i]->width) {
        same = terms_.Bool(false);
        break;
      }
      same = terms_.Both(same, terms_.Equal(others[i], operands[i]));
    }
    if (IsFalse(same)) continue;
    ASSIGN_OR_RETURN(bool holds, oracle_.Proves(path, same));
    if (holds) return absl::OkStatus();
  }
  // Or on a way that no input takes.
  ASSIGN_OR_RETURN(bool never, oracle_.Proves(path, terms_.Bool(false)));
  if (never) return absl::OkStatus();
  for (TermRef operand : operands) {
    absl::StrAppend(&what, " ", Text(operand));
  }
  oracle_.Owes(machine, what);
  return absl::OkStatus();
}

TermRef Runner::WideProduct(TermRef a, TermRef b) {
  TermRef x = terms_.Extract(a, 0, kAddress);
  TermRef y = terms_.Extract(b, 0, kAddress);
  TermRef first = x->id < y->id ? x : y;
  TermRef second = first == x ? y : x;
  // The solver knows no more of it than that it is always the same.
  TermRef upper =
      terms_.Apply(kAddress, "the high half of a product", {first, second});
  upper = terms_.Add(upper,
                     terms_.Multiply(x, terms_.Extract(b, kAddress, kAddress)));
  upper = terms_.Add(upper,
                     terms_.Multiply(terms_.Extract(a, kAddress, kAddress), y));
  std::array halves = {terms_.Multiply(x, y), upper};
  return terms_.Concat(halves);
}

TermRef Runner::WideShift(std::string_view word, TermRef a, TermRef by) {
  int width = a->width;
  by = terms_.Extract(by, 0, kAddress);
  if (!IsConstant(by) || std::cmp_greater_equal(by->value, width)) {
    return terms_.Apply(width, word, {a, by});
  }
  int count = static_cast<int>(by->value);
  if (count == 0) return a;
  if (word == "shl") {
    std::array parts = {terms_.Constant(count, 0),
                        terms_.Extract(a, 0, width - count)};
    return terms_.Concat(parts);
  }
  TermRef rest = terms_.Extract(a, count, width - count);
  return word == "lshr" ? terms_.ZeroExtend(rest, width)
                        : terms_.SignExtend(rest, width);
}

absl::StatusOr<TermRef> Runner::WideArithmetic(Machine &machine, Path &path,
                                               const Instruction &instruction,
                                               TermRef a, TermRef b) {
  int width = a->width;
  const std::string &word = instruction.word;
  auto flag = [&](std::string_view name, const Term *absl_nullable condition) {
    return Defined(machine, path, absl::StrCat(word, " ", name), {a, b},
                   condition);
  };
  if (instruction.no_signed_wrap) RETURN_IF_ERROR(flag("nsw", nullptr));
  if (instruction.no_unsigned_wrap) RETURN_IF_ERROR(flag("nuw", nullptr));
  if (instruction.is_exact) RETURN_IF_ERROR(flag("exact", nullptr));
  if (word == "and") return terms_.Binary(Op::kAnd, a, b);
  if (word == "or") return terms_.Binary(Op::kOr, a, b);
  if (word == "xor") return terms_.Binary(Op::kXor, a, b);
  auto low = [&](TermRef term) { return terms_.Extract(term, 0, kAddress); };
  auto high = [&](TermRef term) {
    return terms_.Extract(term, kAddress, kAddress);
  };
  auto join = [&](TermRef lower, TermRef upper) {
    std::array halves = {lower, upper};
    return terms_.Concat(halves);
  };
  auto carry = [&](TermRef condition) {
    return terms_.ZeroExtend(condition, kAddress);
  };
  if (word == "mul") return WideProduct(a, b);
  if (word == "add") {
    TermRef sum = terms_.Add(low(a), low(b));
    TermRef carried = carry(terms_.Less(Op::kUnsignedLess, sum, low(a)));
    return join(sum, terms_.Add(terms_.Add(high(a), high(b)), carried));
  }
  if (word == "sub") {
    TermRef borrowed = carry(terms_.Less(Op::kUnsignedLess, low(a), low(b)));
    return join(terms_.Subtract(low(a), low(b)),
                terms_.Subtract(terms_.Subtract(high(a), high(b)), borrowed));
  }
  if (word == "shl" || word == "lshr" || word == "ashr") {
    TermRef all = terms_.Constant(width, static_cast<uint64_t>(width));
    RETURN_IF_ERROR(flag("shift", terms_.Less(Op::kUnsignedLess, b, all)));
    return WideShift(word, a, b);
  }
  RETURN_IF_ERROR(flag("division", nullptr));
  return terms_.Apply(width, word, {a, b});
}

absl::StatusOr<TermRef> Runner::OfEach(const Instruction &instruction,
                                       std::span<const TermRef> operands,
                                       OfElement make) {
  TypeRef type = Known(instruction.type);
  if (type->kind != Type::Kind::kVector) return make(type, operands);
  std::vector<TermRef> made;
  for (uint64_t i = 0; i < type->count; ++i) {
    std::vector<TermRef> given;
    for (TermRef operand : operands) {
      int width = operand->width / static_cast<int>(type->count);
      given.push_back(
          terms_.Extract(operand, static_cast<int>(i) * width, width));
    }
    ASSIGN_OR_RETURN(TermRef one, make(type->members[0], given));
    made.push_back(one);
  }
  return terms_.Concat(made);
}

TermRef Runner::ElementOf(std::span<const TermRef> two, int index, int count) {
  int width = two[0]->width / count;
  if (index < 0) return terms_.FreshSymbol(width, kUndefined);
  return terms_.Extract(two[index < count ? 0 : 1], index % count * width,
                        width);
}

absl::StatusOr<TermRef> Runner::OfElements(const Machine &machine,
                                           const Instruction &instruction) {
  std::vector<TermRef> operands = EvaluateAll(machine, instruction.operands);
  TypeRef type = Known(instruction.operands[0].type);
  TermRef whole = operands[0];
  if (instruction.code == Code::kExtractValue ||
      instruction.code == Code::kInsertValue) {
    auto member = static_cast<size_t>(instruction.indices[0]);
    int begin = BitOf(type, member);
    int end = BitOf(type, member + 1);
    if (instruction.code == Code::kExtractValue) {
      return terms_.Extract(whole, begin, end - begin);
    }
    return With(whole, begin, operands[1]);
  }
  auto count = static_cast<int>(type->count);
  int width = whole->width / count;
  if (instruction.code == Code::kShuffle) {
    std::vector<TermRef> parts;
    parts.reserve(instruction.indices.size());
    for (int64_t index : instruction.indices) {
      parts.push_back(ElementOf(operands, static_cast<int>(index), count));
    }
    return terms_.Concat(parts);
  }
  TermRef index = operands.back();
  if (!IsConstant(index) || std::cmp_greater_equal(index->value, count)) {
    return UnimplementedErrorBuilder() << "an unknown element of a vector";
  }
  int begin = static_cast<int>(index->value) * width;
  if (instruction.code == Code::kExtractElement) {
    return terms_.Extract(whole, begin, width);
  }
  return With(whole, begin, operands[1]);
}

TermRef Runner::Flagged(const Instruction &instruction, TermRef value) {
  if (!absl::StrContains(instruction.word, ' ')) return value;
  return terms_.Apply(value->width, instruction.word, {value});
}

TermRef Runner::With(TermRef whole, int begin, TermRef part) {
  std::vector<TermRef> parts;
  int end = begin + part->width;
  if (begin > 0) parts.push_back(terms_.Extract(whole, 0, begin));
  parts.push_back(part);
  if (end < whole->width) {
    parts.push_back(terms_.Extract(whole, end, whole->width - end));
  }
  return terms_.Concat(parts);
}

absl::StatusOr<TermRef> Runner::LoadAny(Machine &machine, Path &path,
                                        TermRef address, TypeRef type,
                                        uint64_t alignment) {
  if (IsScalar(type) && type->bits <= kAddress) {
    return Load(machine, path, address, type, alignment);
  }
  ASSIGN_OR_RETURN(std::vector<Piece> pieces,
                   PiecesOf(machine, path, address, type, alignment));
  std::vector<TermRef> parts;
  for (const Piece &piece : pieces) {
    ASSIGN_OR_RETURN(
        TermRef part,
        Load(machine, path, terms_.AddConstant(address, piece.offset),
             &piece.type, std::min(alignment, SizeOf(&piece.type))));
    parts.push_back(part);
  }
  return terms_.Concat(parts);
}

absl::Status Runner::StoreAny(Machine &machine, Path &path, TermRef address,
                              TermRef value, TypeRef type, uint64_t alignment) {
  if (IsScalar(type) && type->bits <= kAddress) {
    return Store(machine, path, address, value, alignment);
  }
  ASSIGN_OR_RETURN(std::vector<Piece> pieces,
                   PiecesOf(machine, path, address, type, alignment));
  int bit = 0;
  for (const Piece &piece : pieces) {
    RETURN_IF_ERROR(Store(machine, path,
                          terms_.AddConstant(address, piece.offset),
                          terms_.Extract(value, bit, piece.type.bits),
                          std::min(alignment, SizeOf(&piece.type))));
    bit += piece.type.bits;
  }
  return absl::OkStatus();
}

absl::StatusOr<std::vector<Runner::Piece>> Runner::PiecesOf(
    Machine &machine, Path &path, TermRef address, TypeRef type,
    uint64_t alignment) {
  std::vector<Piece> pieces;
  if (type->kind == Type::Kind::kStruct) {
    if (program_.HoldsField(type) ||
        !absl::c_all_of(type->members, [](TypeRef member) {
          return IsScalar(member) && member->bits <= kAddress;
        })) {
      return UnimplementedErrorBuilder() << "a load or a store of a struct";
    }
    for (size_t i = 0; i < type->members.size(); ++i) {
      pieces.push_back(
          {.offset = OffsetOf(type, i), .type = *type->members[i]});
    }
  } else {
    RETURN_IF_ERROR(IsWhole(WidthOf(type)));
    int width = std::min(WidthOf(type), kAddress);
    for (int bit = 0; bit < WidthOf(type); bit += width) {
      pieces.push_back({.offset = static_cast<uint64_t>(bit / kByte),
                        .type = {.kind = Type::Kind::kInteger, .bits = width}});
    }
  }
  // The pieces ask for less.
  RETURN_IF_ERROR(Defined(machine, path,
                          absl::StrCat("a use at a multiple of ", alignment),
                          {address}, MultipleOf(address, alignment)));
  return pieces;
}

absl::Status Runner::Atomic(Machine &machine, Path &path,
                            const Instruction &instruction) {
  std::vector<TermRef> operands = EvaluateAll(machine, instruction.operands);
  TypeRef type = Known(instruction.operands[1].type);
  uint64_t alignment =
      instruction.alignment == 0 ? SizeOf(type) : instruction.alignment;
  ASSIGN_OR_RETURN(TermRef old,
                   LoadAny(machine, path, operands[0], type, alignment));
  TermRef made = operands[1];
  TermRef result = old;
  if (instruction.code == Code::kExchange) {
    TermRef same = terms_.Equal(old, operands[1]);
    made = terms_.Choose(same, operands[2], old);
    std::array both = {old, same};
    result = terms_.Concat(both);
  } else if (instruction.word != "xchg") {
    std::array both = {old, operands[1]};
    ASSIGN_OR_RETURN(made, Calculated(machine, path, instruction, both));
  }
  machine.frames.back().registers.insert_or_assign(instruction.result, result);
  return StoreAny(machine, path, operands[0], made, type, alignment);
}

absl::StatusOr<TermRef> Runner::Calculated(Machine &machine, Path &path,
                                           const Instruction &instruction,
                                           std::span<const TermRef> operands) {
  TermRef a = operands[0];
  int width = a->width;
  if (instruction.word.starts_with("fneg")) {
    return Flagged(
        instruction,
        terms_.Binary(Op::kXor, a,
                      terms_.Constant(width, uint64_t{1} << (width - 1))));
  }
  if (instruction.word.starts_with('f')) {
    return terms_.Apply(width, instruction.word, {a, operands[1]});
  }
  if (width > kAddress) {
    return WideArithmetic(machine, path, instruction, a, operands[1]);
  }
  return Arithmetic(machine, path, instruction, operands);
}

absl::StatusOr<TermRef> Runner::Arithmetic(Machine &machine, Path &path,
                                           const Instruction &instruction,
                                           std::span<const TermRef> operands) {
  TermRef a = operands[0];
  TermRef b = operands[1];
  int width = a->width;
  TermRef zero = terms_.Constant(width, 0);
  auto negative = [&](TermRef term) {
    return terms_.Less(Op::kSignedLess, term, zero);
  };
  const std::string &word = instruction.word;
  auto flag = [&](std::string_view name, const Term *absl_nullable condition) {
    return Defined(machine, path, absl::StrCat(word, " ", name), {a, b},
                   condition);
  };
  if (word == "add") {
    TermRef sum = terms_.Add(a, b);
    if (instruction.no_signed_wrap) {
      TermRef wraps = terms_.Both(terms_.Binary(Op::kXor, a, sum),
                                  terms_.Binary(Op::kXor, b, sum));
      RETURN_IF_ERROR(flag("nsw", terms_.Not(negative(wraps))));
    }
    if (instruction.no_unsigned_wrap) {
      RETURN_IF_ERROR(
          flag("nuw", terms_.Not(terms_.Less(Op::kUnsignedLess, sum, a))));
    }
    return sum;
  }
  if (word == "sub") {
    TermRef difference = terms_.Subtract(a, b);
    if (instruction.no_signed_wrap) {
      TermRef wraps = terms_.Both(terms_.Binary(Op::kXor, a, b),
                                  terms_.Binary(Op::kXor, a, difference));
      RETURN_IF_ERROR(flag("nsw", terms_.Not(negative(wraps))));
    }
    if (instruction.no_unsigned_wrap) {
      RETURN_IF_ERROR(
          flag("nuw", terms_.Not(terms_.Less(Op::kUnsignedLess, a, b))));
    }
    return difference;
  }
  if (word == "mul") {
    TermRef product = terms_.Multiply(a, b);
    if (instruction.no_signed_wrap) {
      const Term *condition = nullptr;
      if (2 * width <= kAddress) {
        TermRef wide = terms_.Multiply(terms_.SignExtend(a, 2 * width),
                                       terms_.SignExtend(b, 2 * width));
        condition = terms_.Equal(wide, terms_.SignExtend(product, 2 * width));
      }
      RETURN_IF_ERROR(flag("nsw", condition));
    }
    if (instruction.no_unsigned_wrap) RETURN_IF_ERROR(flag("nuw", nullptr));
    return product;
  }
  if (word == "and") return terms_.Binary(Op::kAnd, a, b);
  if (word == "xor") return terms_.Binary(Op::kXor, a, b);
  if (word == "or") {
    if (instruction.is_exact) {
      RETURN_IF_ERROR(flag("disjoint", terms_.Equal(terms_.Both(a, b), zero)));
    }
    return terms_.Binary(Op::kOr, a, b);
  }
  if (word == "shl" || word == "lshr" || word == "ashr") {
    TermRef all = terms_.Constant(width, static_cast<uint64_t>(width));
    RETURN_IF_ERROR(flag("shift", terms_.Less(Op::kUnsignedLess, b, all)));
    if (instruction.no_signed_wrap) RETURN_IF_ERROR(flag("nsw", nullptr));
    if (instruction.no_unsigned_wrap) RETURN_IF_ERROR(flag("nuw", nullptr));
    if (instruction.is_exact) RETURN_IF_ERROR(flag("exact", nullptr));
    if (word == "shl") return terms_.Binary(Op::kShiftLeft, a, b);
    if (word == "lshr") return terms_.Binary(Op::kShiftRight, a, b);
    return terms_.Binary(Op::kArithmeticShiftRight, a, b);
  }
  bool is_signed = word == "sdiv" || word == "srem";
  TermRef defined = terms_.Not(terms_.Equal(b, zero));
  if (is_signed) {
    TermRef lowest = terms_.Constant(width, uint64_t{1} << (width - 1));
    TermRef minus_one = terms_.Constant(width, ~uint64_t{0});
    defined = terms_.Both(defined,
                          terms_.Not(terms_.Both(terms_.Equal(a, lowest),
                                                 terms_.Equal(b, minus_one))));
  }
  RETURN_IF_ERROR(flag("division", defined));
  Op divide = is_signed ? Op::kSignedDivide : Op::kUnsignedDivide;
  Op rest = is_signed ? Op::kSignedRemainder : Op::kUnsignedRemainder;
  if (instruction.is_exact) {
    RETURN_IF_ERROR(
        flag("exact", terms_.Equal(terms_.Binary(rest, a, b), zero)));
  }
  return terms_.Binary(word.ends_with("rem") ? rest : divide, a, b);
}

absl::StatusOr<TermRef> Runner::Address(Machine &machine, Path &path,
                                        const Instruction &instruction) {
  std::vector<TermRef> operands = EvaluateAll(machine, instruction.operands);
  TermRef address = operands[0];
  bool is_local = FindLocal(address).has_value();
  TypeRef type = Known(instruction.type);
  for (size_t i = 1; i < operands.size(); ++i) {
    TermRef index = operands[i];
    if (i > 1 && type->kind == Type::Kind::kStruct) {
      if (machine.version == kBefore && instruction.in_bounds && !is_local &&
          !type->name.empty() && !IsPredicate(machine)) {
        path.structs.emplace(type->name, address);
      }
      if (!IsConstant(index) || index->value >= type->members.size()) {
        return UnimplementedErrorBuilder() << "an unknown member";
      }
      size_t member = index->value;
      std::optional<size_t> field =
          is_local ? std::nullopt
                   : program_.FieldOf(machine.version, type, member);
      if (field.has_value()) {
        if (i + 1 != operands.size() || !IsScalar(type->members[member])) {
          return UnimplementedErrorBuilder()
                 << "a part of " << program_.fields()[*field].name;
        }
        TermRef symbol = terms_.Symbol(
            kAddress, absl::StrCat("field:", program_.fields()[*field].name));
        field_symbols_.emplace(symbol, *field);
        return terms_.Add(address, symbol);
      }
      address = terms_.AddConstant(
          address, is_local ? OffsetOf(type, member)
                            : program_.Offset(machine.version, type, member));
      type = type->members[member];
      continue;
    }
    if (i > 1) {
      if (type->kind != Type::Kind::kArray) {
        return UnimplementedErrorBuilder() << "an unknown index";
      }
      type = type->members[0];
    }
    uint64_t size = SizeOf(type);
    if (program_.OldSize(machine.version, size) != size &&
        (!IsConstant(index) || index->value != 0)) {
      return UnimplementedErrorBuilder() << "an array of a struct that grew";
    }
    TermRef wide =
        index->width < kAddress ? terms_.SignExtend(index, kAddress) : index;
    if (instruction.in_bounds && size > 0) {
      // Else the product with `size` might be that of another index.
      TermRef most = terms_.Constant(kAddress, uint64_t{INT64_MAX} / size);
      TermRef least = terms_.Constant(kAddress, ~most->value);
      RETURN_IF_ERROR(Defined(machine, path, "getelementptr index",
                              {wide, terms_.Constant(kAddress, size)},
                              terms_.Not(terms_.Either(
                                  terms_.Less(Op::kSignedLess, most, wide),
                                  terms_.Less(Op::kSignedLess, wide, least)))));
    }
    if (instruction.no_unsigned_wrap) {
      RETURN_IF_ERROR(
          Defined(machine, path, "getelementptr nuw", {wide},
                  terms_.Not(terms_.Less(Op::kSignedLess, wide,
                                         terms_.Constant(kAddress, 0)))));
    }
    address = terms_.Add(
        address, terms_.Multiply(wide, terms_.Constant(kAddress, size)));
  }
  machine.frames.back().pointees.insert_or_assign(instruction.result, type);
  if (!instruction.in_bounds || address == operands[0]) return address;
  ASSIGN_OR_RETURN(Target target, Find(machine, address));
  if (target.kind == Target::Kind::kLocal ||
      target.kind == Target::Kind::kTable) {
    RETURN_IF_ERROR(StaysInside(machine, path, target,
                                terms_.Constant(kAddress, 0), "an address"));
    return address;
  }
  // The struct of a member is there if any other part of it is.
  bool is_member =
      operands.size() > 2 && IsConstant(operands[1]) &&
      operands[1]->value == 0 &&
      path.structs.contains(std::pair(instruction.type->name, operands[0]));
  if (machine.version == kBefore && !IsPredicate(machine)) {
    AssumeExtent(path, address, terms_.Constant(kAddress, 0));
  }
  if (!is_member) {
    RETURN_IF_ERROR(Defined(machine, path, "getelementptr inbounds",
                            {operands[0], address}, nullptr));
  }
  return address;
}

absl::StatusOr<Runner::Target> Runner::Find(const Machine &machine,
                                            TermRef address) const {
  if (std::optional<Local> local = FindLocal(address); local.has_value()) {
    return Target{.kind = Target::Kind::kLocal,
                  .address = local->offset,
                  .frame = local->frame,
                  .variable = local->name};
  }
  if (address->op == Op::kLinear || address->op == Op::kSymbol) {
    std::span<const TermRef> parts = address->arguments;
    if (address->op == Op::kSymbol) parts = std::span(&address, 1);
    for (TermRef part : parts) {
      if (part->op != Op::kSymbol) continue;
      if (auto field = field_symbols_.find(part);
          field != field_symbols_.end()) {
        return Target{.kind = Target::Kind::kField,
                      .address = terms_.Subtract(address, part),
                      .field = field->second};
      }
      if (!part->name.starts_with('@')) continue;
      const GlobalPlace *place =
          program_.FindAddress(machine.version, part->name);
      if (place == nullptr) {
        return UnimplementedErrorBuilder()
               << "memory at " << part->name.substr(0, kMostShown);
      }
      if (!place->table.has_value()) break;
      return Target{.kind = Target::Kind::kTable,
                    .address = terms_.Subtract(address, part),
                    .table = *place->table,
                    .global = place->global};
    }
  }
  return Target{.kind = Target::Kind::kMemory, .address = address};
}

bool Runner::IsOfField(TermRef address) const {
  if (address->op != Op::kLinear) return field_symbols_.contains(address);
  return absl::c_any_of(address->arguments, [this](TermRef part) {
    return field_symbols_.contains(part);
  });
}

absl::Status Runner::KeepsFields(const Machine &machine,
                                 const Instruction &instruction) {
  // Fill and copy look at what they are given.
  if (instruction.code == Code::kCall &&
      instruction.callee.name.starts_with("llvm.")) {
    return absl::OkStatus();
  }
  for (size_t i = 0; i < instruction.operands.size(); ++i) {
    const Value &operand = instruction.operands[i];
    if (operand.kind != Value::Kind::kRegister ||
        instruction.code == Code::kLoad ||
        (instruction.code == Code::kStore && i == 1)) {
      continue;
    }
    if (IsOfField(Evaluate(machine, operand))) {
      return UnimplementedErrorBuilder()
             << "the address of a field goes further";
    }
  }
  return absl::OkStatus();
}

absl::Status Runner::IsSeen(const Machine &machine, size_t field,
                            bool reads) const {
  if (IsPredicate(machine)) return absl::OkStatus();
  const Access &access =
      program_.AccessOf(machine.version, *machine.frames.back().function);
  if ((reads ? access.reads : access.writes).contains(field)) {
    return absl::OkStatus();
  }
  return UnimplementedErrorBuilder()
         << "a use of " << program_.fields()[field].name << " that is not seen";
}

bool Runner::IsPredicate(const Machine &machine) {
  return absl::c_any_of(machine.frames, &Frame::is_predicate);
}

absl::Status Runner::Use(Machine &machine, Path &path, const Target &target,
                         uint64_t size, bool writes, uint64_t alignment) {
  if (target.kind == Target::Kind::kField &&
      static_cast<int>(size) * kByte != program_.fields()[target.field].cell) {
    return UnimplementedErrorBuilder() << "a use of a part of a field";
  }
  if (IsPredicate(machine)) return absl::OkStatus();
  if (machine.version == kBefore && IsConstant(target.address) &&
      target.kind != Target::Kind::kLocal &&
      target.kind != Target::Kind::kTable) {
    // Nothing is at a constant address, such as that of a member of a null
    // struct.
    Assume(path, terms_.Bool(false), true);
    return absl::OkStatus();
  }
  std::string what =
      absl::StrCat(writes ? "a write of " : "a read of ", size, " bytes");
  if (target.kind == Target::Kind::kMemory ||
      target.kind == Target::Kind::kField) {
    if (machine.version == kNow && target.kind == Target::Kind::kField &&
        path.structs.contains(std::pair(
            program_.fields()[target.field].field.type, target.address))) {
      return absl::OkStatus();
    }
    auto at_multiples = [&](std::string_view use, uint64_t of) {
      std::string text = absl::StrCat(use, size, " bytes");
      if (of != size) absl::StrAppend(&text, " at a multiple of ", of);
      return text;
    };
    if (machine.version == kNow) {
      return Defined(
          machine, path,
          at_multiples(writes ? "a write of " : "a read of ", alignment),
          {target.address}, nullptr);
    }
    // Who may write may read, and a multiple of 8 is one of 4. As most are of
    // the size, no others are noted for them but 1.
    std::vector<uint64_t> multiples = {1};
    if (alignment >= size && size > 1) multiples.push_back(size);
    for (uint64_t of = 2; alignment != size && of <= alignment; of *= 2) {
      if (of != size) multiples.push_back(of);
    }
    for (std::string_view use : {"a read of ", "a write of "}) {
      if (use == "a write of " && !writes) continue;
      for (uint64_t of : multiples) {
        RETURN_IF_ERROR(Defined(machine, path, at_multiples(use, of),
                                {target.address}, nullptr));
      }
    }
    return absl::OkStatus();
  }
  if (target.kind == Target::Kind::kTable && writes) {
    return UnimplementedErrorBuilder() << "a write to a constant";
  }
  return StaysInside(machine, path, target, terms_.Constant(kAddress, size),
                     std::move(what));
}

TypeRef Runner::TypeOf(const Machine &machine, const Target &target) {
  if (target.kind == Target::Kind::kTable) return Known(target.global->type);
  return machine.frames[target.frame].variables.at(target.variable).type;
}

absl::Status Runner::StaysInside(Machine &machine, Path &path,
                                 const Target &target, TermRef size,
                                 std::string_view what) {
  uint64_t all = SizeOf(TypeOf(machine, target));
  TermRef end = terms_.Constant(kAddress, all);
  TermRef passes =
      terms_.Either(terms_.Less(Op::kUnsignedLess, end, size),
                    terms_.Less(Op::kUnsignedLess, terms_.Subtract(end, size),
                                target.address));
  // The old version did the same only if what it used was as large.
  return Defined(machine, path, absl::StrCat(what, " of ", all),
                 {target.address, size}, terms_.Not(passes));
}

absl::StatusOr<TermRef> Runner::Load(Machine &machine, Path &path,
                                     TermRef address, TypeRef type,
                                     uint64_t alignment) {
  RETURN_IF_ERROR(IsWhole(type->bits));
  uint64_t size = SizeOf(type);
  int width = static_cast<int>(size) * kByte;
  ASSIGN_OR_RETURN(Target target, Find(machine, address));
  RETURN_IF_ERROR(Use(machine, path, target, size, false, alignment));
  TermRef value = terms_.Constant(width, 0);
  switch (target.kind) {
    case Target::Kind::kMemory:
      value = terms_.Load(machine.memory, target.address, width);
      break;
    case Target::Kind::kField:
      value = terms_.Load(machine.fields[target.field], target.address, width);
      if (const auto &range = program_.fields()[target.field].field.range;
          range.has_value() && value->op == Op::kLoad &&
          kept_.contains(value->arguments[0])) {
        if (range->first == range->second) {
          value = terms_.Constant(width, static_cast<uint64_t>(range->first));
          break;
        }
        Assume(path, IsWithin(value, *range), true);
      }
      if (const auto &extent = program_.fields()[target.field].field.extent;
          extent.has_value() && value->op == Op::kLoad &&
          kept_.contains(value->arguments[0])) {
        extents_.emplace(value, *extent);
      }
      if (machine.version == kNow) {
        ASSIGN_OR_RETURN(value, oracle_.Learn(path, target.field, value));
      }
      break;
    case Target::Kind::kLocal: {
      const Variable &variable =
          machine.frames[target.frame].variables.at(target.variable);
      value = terms_.Load(variable.content, target.address, width);
      break;
    }
    case Target::Kind::kTable: {
      if (IsConstant(target.address)) {
        uint64_t offset = target.address->value;
        // chosen: 8 bytes, the size of an address.
        constexpr uint64_t kAddressSize = 8;
        for (const auto &[at, pointed_to] : target.global->addresses) {
          if (at == offset && size == kAddressSize) {
            return Evaluate(machine, pointed_to);
          }
          if (at < offset + size && offset < at + kAddressSize) {
            return UnimplementedErrorBuilder()
                   << "a load of a part of an address";
          }
        }
        if (offset + size <= target.global->bytes.size()) {
          uint64_t number = 0;
          for (uint64_t i = size; i-- > 0;) {
            number = number << kByte | target.global->bytes[offset + i];
          }
          return terms_.Constant(width, number);
        }
      }
      value = terms_.Load(terms_.Table(target.table), target.address, width);
      break;
    }
  }
  if (type->bits == 1) {
    RETURN_IF_ERROR(Defined(
        machine, path, "a read of a bit", {value},
        terms_.Less(Op::kUnsignedLess, value, terms_.Constant(kByte, 2))));
    return terms_.Extract(value, 0, 1);
  }
  return value;
}

TermRef Runner::IsWithin(TermRef value,
                         const std::pair<int64_t, int64_t> &range) {
  auto number = [&](int64_t limit) {
    return terms_.Constant(value->width, static_cast<uint64_t>(limit));
  };
  return terms_.Not(
      terms_.Either(terms_.Less(Op::kSignedLess, value, number(range.first)),
                    terms_.Less(Op::kSignedLess, number(range.second), value)));
}

void Runner::AssumeExtent(Path &path, TermRef address, TermRef size) {
  std::span<const TermRef> parts = address->arguments;
  if (address->op != Op::kLinear) parts = std::span(&address, 1);
  for (TermRef part : parts) {
    auto extent = extents_.find(part);
    if (extent == extents_.end()) continue;
    TermRef most = terms_.Constant(kAddress, extent->second);
    TermRef offset = terms_.Subtract(address, part);
    for (TermRef within : {offset, size, terms_.Add(offset, size)}) {
      Assume(path, terms_.Less(Op::kUnsignedLess, most, within), false);
    }
    return;
  }
}

absl::Status Runner::KeepsLimits(const Machine &machine, Path &path) {
  for (const auto &[field, value] : std::exchange(path.written, {})) {
    const FieldMemory &memory = program_.fields()[field];
    if (memory.field.range.has_value()) {
      ASSIGN_OR_RETURN(
          bool holds,
          oracle_.Proves(path, IsWithin(value, *memory.field.range)));
      if (!holds) {
        oracle_.Fails(
            machine,
            absl::StrCat(memory.name, " may leave its range: ", Text(value)));
      }
    }
    if (!memory.field.extent.has_value() ||
        (IsConstant(value) && value->value == 0)) {
      continue;
    }
    bool holds = false;
    for (const auto &[address, size] : path.allocated) {
      if (address != value) continue;
      TermRef most = terms_.Constant(kAddress, *memory.field.extent);
      ASSIGN_OR_RETURN(
          holds, oracle_.Proves(path, terms_.Not(terms_.Less(Op::kUnsignedLess,
                                                             most, size))));
    }
    if (!holds) {
      oracle_.Fails(machine, absl::StrCat(memory.name,
                                          " may point to more: ", Text(value)));
    }
  }
  return absl::OkStatus();
}

void Runner::Forget(Path &path) {
  path.structs.clear();
  path.allocated.clear();
  for (auto &[what, done] : path.done) {
    std::erase_if(done, [](const std::vector<TermRef> &operands) {
      return operands[0]->width == kAddress;
    });
  }
}

absl::Status Runner::Store(Machine &machine, Path &path, TermRef address,
                           TermRef value, uint64_t alignment) {
  RETURN_IF_ERROR(IsWhole(value->width));
  if (value->width == 1) value = terms_.ZeroExtend(value, kByte);
  ASSIGN_OR_RETURN(Target target, Find(machine, address));
  RETURN_IF_ERROR(Use(machine, path, target,
                      static_cast<uint64_t>(value->width / kByte), true,
                      alignment));
  if (target.kind == Target::Kind::kMemory) {
    machine.memory = terms_.Store(machine.memory, target.address, value);
  } else if (target.kind == Target::Kind::kField) {
    const Field &field = program_.fields()[target.field].field;
    if (!IsPredicate(machine) &&
        (field.range.has_value() || field.extent.has_value())) {
      path.written.emplace_back(target.field, value);
    }
    machine.fields[target.field] =
        terms_.Store(machine.fields[target.field], target.address, value);
  } else {
    Variable &variable =
        machine.frames[target.frame].variables.at(target.variable);
    variable.content = terms_.Store(variable.content, target.address, value);
  }
  return absl::OkStatus();
}

absl::Status Runner::CopyMembers(Machine &machine, Path &path, TypeRef type,
                                 TermRef to, TermRef from) {
  bool to_local = FindLocal(to).has_value();
  bool from_local = FindLocal(from).has_value();
  for (size_t member = 0; member < type->members.size(); ++member) {
    TypeRef part = type->members[member];
    std::optional<size_t> field =
        program_.FieldOf(machine.version, type, member);
    auto address = [&](TermRef base, bool is_local) {
      if (!is_local && field.has_value()) {
        TermRef symbol = terms_.Symbol(
            kAddress, absl::StrCat("field:", program_.fields()[*field].name));
        field_symbols_.emplace(symbol, *field);
        return terms_.Add(base, symbol);
      }
      return terms_.AddConstant(
          base, is_local ? OffsetOf(type, member)
                         : program_.Offset(machine.version, type, member));
    };
    ASSIGN_OR_RETURN(TermRef value,
                     Load(machine, path, address(from, from_local), part,
                          /*alignment=*/1));
    RETURN_IF_ERROR(Store(machine, path, address(to, to_local), value,
                          /*alignment=*/1));
  }
  return absl::OkStatus();
}

absl::Status Runner::DefinedAt(Machine &machine, Path &path,
                               std::string_view name, TermRef to, TermRef size,
                               TermRef from) {
  if (absl::StrContains(name, "memset")) {
    return Defined(machine, path, "a fill of, of", {to, size}, nullptr);
  }
  bool is_move = absl::StrContains(name, "memmove");
  // What memcpy may do, memmove may too.
  if (is_move || machine.version == kBefore) {
    RETURN_IF_ERROR(Defined(machine, path, "a move to, of, from",
                            {to, size, from}, nullptr));
  }
  if (is_move) return absl::OkStatus();
  return Defined(machine, path, "a copy to, of, from", {to, size, from},
                 nullptr);
}

absl::Status Runner::FillOrCopy(Machine &machine, Path &path,
                                const Instruction &instruction) {
  // source: LLVM's memcpy and memset: to, from or the byte, and the size.
  constexpr size_t kFilled = 3;
  bool is_copy = !absl::StrContains(instruction.callee.name, "memset");
  std::vector<TermRef> operands =
      EvaluateAll(machine, std::span(instruction.operands).first(kFilled));
  TermRef to = operands[0];
  TermRef size = terms_.ZeroExtend(operands[2], kAddress);
  // By the size in this version.
  auto spans_of = [&, counted = size](size_t field) {
    return IsConstant(counted)
               ? program_.SpansOf(machine.version, field, counted->value)
               : std::vector<Program::Span>();
  };
  bool may_be_of_fields = MayBeOfFields(machine.version, size);
  // The whole of a struct that has grown is the whole of the old one, where the
  // old version has shown that there is one.
  uint64_t old_size =
      IsConstant(size) ? program_.OldSize(machine.version, size->value) : 0;
  auto is_struct = [&](TermRef address) {
    return absl::c_any_of(path.structs,
                          [&](const auto &found) {
                            return found.second == address &&
                                   program_.HasGrownTo(found.first,
                                                       size->value);
                          }) ||
           absl::c_any_of(path.allocated, [&](const auto &given) {
             return given.first == address &&
                    given.second == terms_.Constant(kAddress, old_size);
           });
  };
  if (IsConstant(size) && old_size != size->value && is_struct(to) &&
      (!is_copy || is_struct(operands[1]))) {
    size = terms_.Constant(kAddress, old_size);
  }
  if (IsOfField(to) || (is_copy && IsOfField(operands[1]))) {
    return UnimplementedErrorBuilder() << "a fill or a copy of a field";
  }
  ASSIGN_OR_RETURN(Target target, Find(machine, to));
  Frame &frame = machine.frames.back();
  if (is_copy && IsConstant(size)) {
    TermRef from = operands[1];
    // A struct is copied by its members, some of which may have a memory of
    // their own. If the variable is of another struct of this size, those are
    // not known.
    bool is_local = FindLocal(to).has_value() && FindLocal(from).has_value();
    auto is_of_another = [&](TypeRef type) {
      for (size_t i = 0; i < machine.fields.size(); ++i) {
        if (!spans_of(i).empty() &&
            program_.fields()[i].field.type != type->name) {
          return true;
        }
      }
      return false;
    };
    for (const Value &operand : std::span(instruction.operands).first(2)) {
      auto pointee = frame.pointees.find(operand.name);
      if (pointee == frame.pointees.end()) continue;
      TypeRef type = pointee->second;
      if (IsOfNumbers(type) && SizeOf(type) == size->value &&
          (is_local || !is_of_another(type))) {
        return CopyMembers(machine, path, type, to, from);
      }
    }
  }
  if (target.kind == Target::Kind::kLocal && !is_copy) {
    Variable &variable =
        machine.frames[target.frame].variables.at(target.variable);
    RETURN_IF_ERROR(StaysInside(machine, path, target, size, "a fill"));
    variable.content =
        terms_.Fill(variable.content, target.address, size, operands[1]);
    return absl::OkStatus();
  }
  if (may_be_of_fields) {
    return UnimplementedErrorBuilder() << "a fill or a copy of several structs";
  }
  if (target.kind == Target::Kind::kLocal) {
    ASSIGN_OR_RETURN(Target source, Find(machine, operands[1]));
    for (size_t i = 0; i < machine.fields.size(); ++i) {
      if (source.kind == Target::Kind::kMemory && !spans_of(i).empty()) {
        return UnimplementedErrorBuilder() << "a copy of a field to a variable";
      }
    }
    return CopyToVariable(machine, path, target, source, operands[1], size);
  }
  if (target.kind != Target::Kind::kMemory) {
    return UnimplementedErrorBuilder() << "a fill of a constant";
  }
  bool is_allocated = absl::c_any_of(path.allocated, [&](const auto &given) {
    return given.first == to && given.second == size;
  });
  if (machine.version == kBefore && !IsPredicate(machine)) {
    AssumeExtent(path, to, size);
  }
  if (!is_allocated || is_copy) {
    RETURN_IF_ERROR(DefinedAt(machine, path, instruction.callee.name, to, size,
                              operands[1]));
  }
  if (!is_copy) {
    TermRef byte = operands[1];
    machine.memory = terms_.Fill(machine.memory, to, size, byte);
    for (size_t i = 0; i < machine.fields.size(); ++i) {
      std::vector<Program::Span> spans = spans_of(i);
      if (spans.empty()) continue;
      RETURN_IF_ERROR(IsSeen(machine, i, false));
      if (!IsConstant(byte) || byte->value != 0) {
        return UnimplementedErrorBuilder() << "a fill of a field";
      }
      ClearField(machine, i, to, spans);
    }
    return absl::OkStatus();
  }
  ASSIGN_OR_RETURN(Target source, Find(machine, operands[1]));
  if (source.kind != Target::Kind::kMemory) {
    RETURN_IF_ERROR(StaysInside(machine, path, source, size, "a copy"));
    for (size_t i = 0; i < machine.fields.size(); ++i) {
      if (!spans_of(i).empty()) {
        return UnimplementedErrorBuilder()
               << "a copy of a field from a variable";
      }
    }
  }
  TermRef from_memory = machine.memory;
  std::vector<TermRef> from_fields = machine.fields;
  if (source.kind == Target::Kind::kTable) {
    from_memory = terms_.Table(source.table);
  } else if (source.kind == Target::Kind::kLocal) {
    from_memory =
        machine.frames[source.frame].variables.at(source.variable).content;
  }
  machine.memory =
      terms_.Copy(machine.memory, to, from_memory, source.address, size);
  if (source.kind != Target::Kind::kMemory) return absl::OkStatus();
  for (size_t i = 0; i < machine.fields.size(); ++i) {
    for (const Program::Span &span : spans_of(i)) {
      RETURN_IF_ERROR(IsSeen(machine, i, true));
      RETURN_IF_ERROR(IsSeen(machine, i, false));
      machine.fields[i] = terms_.Copy(
          machine.fields[i], terms_.AddConstant(to, span.offset),
          from_fields[i], terms_.AddConstant(operands[1], span.offset),
          terms_.Constant(kAddress, span.size));
    }
  }
  return absl::OkStatus();
}

absl::Status Runner::CopyToVariable(Machine &machine, Path &path,
                                    const Target &target, const Target &source,
                                    TermRef from, TermRef size) {
  RETURN_IF_ERROR(StaysInside(machine, path, target, size, "a copy"));
  TermRef from_memory = machine.memory;
  if (source.kind == Target::Kind::kMemory) {
    if (machine.version == kBefore && !IsPredicate(machine)) {
      AssumeExtent(path, from, size);
    }
    RETURN_IF_ERROR(
        Defined(machine, path, "a copy from, of", {from, size}, nullptr));
  } else {
    RETURN_IF_ERROR(StaysInside(machine, path, source, size, "a copy"));
    if (source.kind == Target::Kind::kTable) {
      from_memory = terms_.Table(source.table);
    } else if (source.variable == target.variable) {
      return UnimplementedErrorBuilder() << "a copy of a variable to itself";
    } else {
      from_memory =
          machine.frames[source.frame].variables.at(source.variable).content;
    }
  }
  Variable &variable =
      machine.frames[target.frame].variables.at(target.variable);
  variable.content = terms_.Copy(variable.content, target.address, from_memory,
                                 source.address, size);
  return absl::OkStatus();
}

bool Runner::MayBeOfFields(Version version, TermRef size) const {
  if (IsConstant(size) && program_.IsSizeOfStruct(version, size->value)) {
    return false;
  }
  uint64_t factor = FactorOf(size);
  return factor > 0 &&
         absl::c_any_of(program_.ModuleOf(version).structs,
                        [&](const auto &entry) {
                          uint64_t of_struct = SizeOf(entry.second);
                          return of_struct > 0 && factor % of_struct == 0 &&
                                 program_.HoldsField(entry.second);
                        });
}

void Runner::Begin(Machine &machine, const std::string &name) {
  size_t depth = machine.frames.size() - 1;
  auto found = machine.frames.back().variables.find(name);
  if (found == machine.frames.back().variables.end()) {
    Renew(machine, name);
    return;
  }
  int life = ++machine.lives[LocalName(depth, name)];
  found->second.content = terms_.AnyMemory(
      absl::StrCat(kUndefined, " ", LocalName(depth, name), "#", life));
}

void Runner::Renew(Machine &machine, const std::string &name) {
  const Frame &frame = machine.frames.back();
  TermRef address = frame.registers.at(name);
  int life = ++machine.lives[address->name];
  machine.memory = terms_.Copy(
      machine.memory, address,
      terms_.AnyMemory(absl::StrCat(kUndefined, " ", address->name, "#", life)),
      terms_.Constant(kAddress, 0),
      terms_.Constant(kAddress, SizeOf(frame.pointees.at(name))));
}

TermRef Runner::Swapped(TermRef value, int width) {
  std::vector<TermRef> parts;
  for (int begin = 0; begin < value->width; begin += width) {
    // The last word of a number is the first one then.
    std::vector<TermRef> words;
    for (int bit = 0; bit < width; bit += kAddress) {
      words.push_back(SwappedWord(
          terms_.Extract(value, begin + bit, std::min(kAddress, width - bit))));
    }
    parts.insert(parts.end(), words.rbegin(), words.rend());
  }
  return terms_.Concat(parts);
}

TermRef Runner::SwappedWord(TermRef value) {
  TermRef swapped = terms_.Constant(value->width, 0);
  for (int bit = 0; bit < value->width; bit += kByte) {
    TermRef byte =
        terms_.ZeroExtend(terms_.Extract(value, bit, kByte), value->width);
    TermRef factor = terms_.Constant(
        value->width, uint64_t{1} << (value->width - kByte - bit));
    swapped = terms_.Add(swapped, terms_.Multiply(byte, factor));
  }
  return swapped;
}

absl::Status Runner::Assume(Machine &machine, Path &path,
                            const Instruction &instruction) {
  std::vector<TermRef> operands = EvaluateAll(machine, instruction.operands);
  RETURN_IF_ERROR(
      Defined(machine, path, "an assumption", {operands[0]}, operands[0]));
  size_t first = 1;
  for (const auto &[what, count] : instruction.bundles) {
    auto begin = operands.begin() + static_cast<std::ptrdiff_t>(first);
    std::vector<TermRef> of(begin, begin + static_cast<std::ptrdiff_t>(count));
    first += count;
    const Term *condition = nullptr;
    if (what == "align" && count == 2 && IsConstant(of[1])) {
      condition = MultipleOf(of[0], of[1]->value);
    }
    RETURN_IF_ERROR(Defined(machine, path,
                            absl::StrCat("an assumption of ", what),
                            std::move(of), condition));
  }
  return absl::OkStatus();
}

const Term *absl_nullable Runner::MultipleOf(TermRef address, uint64_t number) {
  if (!std::has_single_bit(number)) return nullptr;
  return terms_.Equal(
      terms_.Both(address, terms_.Constant(kAddress, number - 1)),
      terms_.Constant(kAddress, 0));
}

// Whether an intrinsic reads and writes no memory, and so gives always the same
// of the same numbers.
bool Runner::IsOnlyOfItsNumbers(Version version,
                                const Instruction &instruction) const {
  const std::string &name = instruction.callee.name;
  // Though LLVM says so of these, they are of the place where they are.
  bool is_of_the_place = name.starts_with("llvm.returnaddress") ||
                         name.starts_with("llvm.frameaddress") ||
                         name.starts_with("llvm.objectsize.");
  // The reader refuses a call of what is not declared.
  const Function &declared =
      program_.ModuleOf(version).functions.find(name)->second;
  return !is_of_the_place && !instruction.operands.empty() &&
         WidthOf(Known(instruction.type)) > 0 &&
         absl::c_linear_search(declared.attributes, "memory(none)");
}

absl::Status Runner::Intrinsic(Machine &machine, Path &path,
                               const Instruction &instruction) {
  const std::string &name = instruction.callee.name;
  if (name.starts_with("llvm.lifetime.start")) {
    Begin(machine, instruction.operands[0].name);
    return absl::OkStatus();
  }
  if (name.starts_with("llvm.lifetime.end") ||
      name.starts_with("llvm.prefetch.")) {
    return absl::OkStatus();
  }
  if (name.starts_with("llvm.memcpy.") || name.starts_with("llvm.memset.") ||
      name.starts_with("llvm.memmove.")) {
    RETURN_IF_ERROR(WatchFill(machine, instruction));
    return FillOrCopy(machine, path, instruction);
  }
  std::vector<TermRef> operands = EvaluateAll(machine, instruction.operands);
  auto set = [&](TermRef value) {
    machine.frames.back().registers.insert_or_assign(instruction.result, value);
    return absl::OkStatus();
  };
  // There is one thread. The other gives its first operand, and says what that
  // is most often.
  if (name.starts_with("llvm.threadlocal.address.") ||
      name.starts_with("llvm.expect.")) {
    return set(operands[0]);
  }
  if (name.starts_with("llvm.bswap.")) {
    TypeRef type = Known(instruction.type);
    bool is_vector = type->kind == Type::Kind::kVector;
    return set(
        Swapped(operands[0], WidthOf(is_vector ? type->members[0] : type)));
  }
  if (name == "llvm.assume") return Assume(machine, path, instruction);
  // Of what it does with them, nothing is known.
  if (IsOnlyOfItsNumbers(machine.version, instruction)) {
    RETURN_IF_ERROR(Defined(machine, path, absl::StrCat("a call of ", name),
                            operands, nullptr));
    std::string_view flags = instruction.word;
    absl::ConsumePrefix(&flags, "call");
    return set(terms_.Apply(WidthOf(Known(instruction.type)),
                            absl::StrCat(name, flags), operands));
  }
  return UnimplementedErrorBuilder() << "a call of " << name;
}

TermRef Runner::Allocate(Machine &machine, const Instruction &instruction) {
  Frame &frame = machine.frames.back();
  size_t depth = machine.frames.size() - 1;
  bool escapes =
      program_.Escaping(*frame.function).contains(instruction.result);
  std::string name = LocalName(depth, instruction.result);
  if (escapes) {
    absl::StrAppend(&name, " ", SizeOf(Known(instruction.type)), " shared");
  }
  TermRef address = terms_.Symbol(kAddress, name);
  frame.pointees.insert_or_assign(instruction.result, instruction.type);
  if (!escapes) {
    locals_.emplace(address, std::pair(depth, instruction.result));
    frame.variables.insert_or_assign(
        instruction.result, Variable{.content = terms_.FreshMemory("unset"),
                                     .type = Known(instruction.type)});
    Begin(machine, instruction.result);
  } else {
    frame.registers.insert_or_assign(instruction.result, address);
    // Unless a call before this one had one there, that is so.
    if (machine.lives.contains(address->name)) {
      Renew(machine, instruction.result);
    }
  }
  return address;
}

TermRef Runner::Compared(std::string_view word,
                         std::span<const TermRef> operands) {
  if (word.starts_with("fcmp")) {
    return terms_.Apply(1, word, {operands.begin(), operands.end()});
  }
  if (word == "eq") return terms_.Equal(operands[0], operands[1]);
  if (word == "ne") {
    return terms_.Not(terms_.Equal(operands[0], operands[1]));
  }
  Op op = word.starts_with('s') ? Op::kSignedLess : Op::kUnsignedLess;
  word.remove_prefix(1);
  if (word == "lt") return terms_.Less(op, operands[0], operands[1]);
  if (word == "gt") return terms_.Less(op, operands[1], operands[0]);
  if (word == "ge") {
    return terms_.Not(terms_.Less(op, operands[0], operands[1]));
  }
  return terms_.Not(terms_.Less(op, operands[1], operands[0]));
}

absl::StatusOr<TermRef> Runner::Converted(Machine &machine, Path &path,
                                          const Instruction &instruction,
                                          TermRef value, TypeRef type) {
  int width = type->bits;
  // Without what is said of how exact it has to be.
  std::string_view word = instruction.word;
  word = word.substr(0, word.find(' '));
  // Of floating-point numbers.
  if (word == "fpext" || word == "fptrunc" || word.ends_with("tofp") ||
      word.starts_with("fpto")) {
    if (word.starts_with("fpto")) {
      RETURN_IF_ERROR(Defined(machine, path, absl::StrCat(word, " ", width),
                              {value}, nullptr));
    }
    if (instruction.is_exact) {
      RETURN_IF_ERROR(Defined(machine, path, absl::StrCat(word, " nneg"),
                              {value}, nullptr));
    }
    return terms_.Apply(width, instruction.word, {value});
  }
  if (instruction.word == "sext") {
    return terms_.SignExtend(value, width);
  }
  for (auto [promised, name] :
       std::initializer_list<std::pair<bool, std::string_view>>{
           {instruction.no_signed_wrap, " nsw"},
           {instruction.no_unsigned_wrap, " nuw"},
           {instruction.is_exact, " nneg"}}) {
    if (!promised) continue;
    RETURN_IF_ERROR(Defined(machine, path, absl::StrCat(instruction.word, name),
                            {value}, nullptr));
  }
  return value->width <= width ? terms_.ZeroExtend(value, width)
                               : terms_.Extract(value, 0, width);
}

void Runner::Watch(Machine &machine, std::string_view what,
                   std::vector<TermRef> operands) {
  if (machine.uses != nullptr) operands.push_back(Known(machine.uses));
  machine.uses = terms_.Apply(kAddress, absl::StrCat("volatile ", what),
                              std::move(operands));
}

absl::Status Runner::WatchFill(Machine &machine,
                               const Instruction &instruction) {
  if (instruction.operands.back().number == 0) return absl::OkStatus();
  if (!instruction.callee.name.starts_with("llvm.memset.")) {
    return UnimplementedErrorBuilder() << "a volatile copy";
  }
  Watch(machine, "fill", EvaluateAll(machine, instruction.operands));
  return absl::OkStatus();
}

uint64_t Runner::AlignmentAt(const Instruction &instruction) {
  TypeRef type = Known(instruction.type);
  if (instruction.alignment != 0) return instruction.alignment;
  return IsScalar(type) ? SizeOf(type) : AlignmentOf(type);
}

absl::StatusOr<TermRef> Runner::Loaded(Machine &machine, Path &path,
                                       const Instruction &instruction) {
  TermRef address = Evaluate(machine, instruction.operands[0]);
  TypeRef type = Known(instruction.type);
  ASSIGN_OR_RETURN(TermRef value, LoadAny(machine, path, address, type,
                                          AlignmentAt(instruction)));
  if (instruction.is_volatile) {
    Watch(machine, absl::StrCat("load", value->width), {address});
    // Whatever there is may have changed it.
    value = terms_.Apply(value->width, "volatile", {Known(machine.uses)});
  }
  if (instruction.range.has_value()) {
    TermRef least = terms_.Constant(value->width, instruction.range->first);
    TermRef end = terms_.Constant(value->width, instruction.range->second);
    RETURN_IF_ERROR(
        Defined(machine, path, "a number of a range", {value, least, end},
                terms_.Not(terms_.Either(
                    terms_.Less(Op::kUnsignedLess, value, least),
                    terms_.Not(terms_.Less(Op::kUnsignedLess, value, end))))));
  }
  TermRef zero = terms_.Constant(value->width, 0);
  if (instruction.is_nonnull) {
    RETURN_IF_ERROR(Defined(machine, path, "an address that is not null",
                            {value}, terms_.Not(terms_.Equal(value, zero))));
  }
  TermRef multiple = terms_.Constant(value->width, instruction.multiple);
  if (instruction.multiple > 1) {
    RETURN_IF_ERROR(Defined(
        machine, path, "a multiple", {value, multiple},
        terms_.Equal(terms_.Binary(Op::kUnsignedRemainder, value, multiple),
                     zero)));
  }
  return value;
}

absl::StatusOr<TermRef> Runner::Computed(Machine &machine, Path &path,
                                         const Instruction &instruction) {
  std::vector<TermRef> operands = EvaluateAll(machine, instruction.operands);
  // One bit for a whole vector, or the same bits as another type.
  if ((instruction.code == Code::kSelect && operands[0]->width == 1) ||
      (instruction.code == Code::kCast && instruction.word == "bitcast")) {
    if (instruction.code == Code::kCast) return operands[0];
    return Flagged(instruction,
                   terms_.Choose(operands[0], operands[1], operands[2]));
  }
  return OfEach(instruction, operands,
                [&](TypeRef type,
                    std::span<const TermRef> given) -> absl::StatusOr<TermRef> {
                  if (instruction.code == Code::kBinary) {
                    return Calculated(machine, path, instruction, given);
                  }
                  if (instruction.code == Code::kCompare) {
                    return Compared(instruction.word, given);
                  }
                  if (instruction.code == Code::kCast) {
                    return Converted(machine, path, instruction, given[0],
                                     type);
                  }
                  return Flagged(instruction,
                                 terms_.Choose(given[0], given[1], given[2]));
                });
}

absl::Status Runner::Step(Machine &machine, Path &path,
                          const Instruction &instruction) {
  Frame &frame = machine.frames.back();
  auto set = [&](TermRef value) {
    frame.registers.insert_or_assign(instruction.result, value);
    return absl::OkStatus();
  };
  if (instruction.code == Code::kAlloca) {
    return set(Allocate(machine, instruction));
  }
  if (instruction.code == Code::kLoad) {
    ASSIGN_OR_RETURN(TermRef value, Loaded(machine, path, instruction));
    return set(value);
  }
  if (instruction.code == Code::kStore) {
    std::vector<TermRef> operands = EvaluateAll(machine, instruction.operands);
    TypeRef type = Known(instruction.type);
    if (instruction.is_volatile) Watch(machine, "store", operands);
    return StoreAny(machine, path, operands[1], operands[0], type,
                    AlignmentAt(instruction));
  }
  if (instruction.code == Code::kAddress) {
    ASSIGN_OR_RETURN(TermRef address, Address(machine, path, instruction));
    return set(address);
  }
  if (instruction.code == Code::kBinary || instruction.code == Code::kCompare ||
      instruction.code == Code::kCast || instruction.code == Code::kSelect) {
    ASSIGN_OR_RETURN(TermRef value, Computed(machine, path, instruction));
    return set(value);
  }
  if (instruction.code == Code::kExtractValue ||
      instruction.code == Code::kInsertValue ||
      instruction.code == Code::kExtractElement ||
      instruction.code == Code::kInsertElement ||
      instruction.code == Code::kShuffle) {
    ASSIGN_OR_RETURN(TermRef value, OfElements(machine, instruction));
    return set(value);
  }
  if (instruction.code == Code::kAtomic ||
      instruction.code == Code::kExchange) {
    return Atomic(machine, path, instruction);
  }
  // There is one thread.
  if (instruction.code == Code::kFence) return absl::OkStatus();
  if (instruction.code == Code::kFreeze) {
    TermRef value = Evaluate(machine, instruction.operands[0]);
    return set(value);
  }
  // Run does the others itself, and Go has done the phis of a block.
  return InternalErrorBuilder() << "an instruction out of its place";
}

absl::Status Runner::Promised(Machine &machine, Path &path, TermRef value,
                              std::span<const std::string> promises) {
  for (const std::string &promise : promises) {
    const Term *condition = nullptr;
    if (promise == "nonnull") {
      condition = terms_.Not(terms_.Equal(value, terms_.Constant(kAddress, 0)));
    }
    RETURN_IF_ERROR(Defined(machine, path, absl::StrCat("something ", promise),
                            {value}, condition));
  }
  return absl::OkStatus();
}

absl::Status Runner::PromisedOfCall(Machine &machine, Path &path,
                                    const Event &event,
                                    std::span<const std::string> attributes) {
  if (attributes.empty()) return absl::OkStatus();
  // The promise may be true of these arguments and this memory alone. That a
  // memory is the same is not asked, so it has to be the same term. A variable
  // that a call is given is in the memory.
  std::vector<TermRef> operands = {terms_.Bool(true)};
  std::string memories = absl::StrCat(machine.memory->id);
  for (TermRef memory : machine.fields) {
    absl::StrAppend(&memories, " ", memory->id);
  }
  operands.insert(operands.end(), event.arguments.begin(),
                  event.arguments.end());
  for (const std::string &attribute : attributes) {
    RETURN_IF_ERROR(Defined(machine, path,
                            absl::StrCat("a call of ", event.callee, ", ",
                                         attribute, ", with memory ", memories),
                            operands, nullptr));
  }
  return absl::OkStatus();
}

Event Runner::Call(Machine &machine, const Instruction &instruction) {
  Event event = {.kind = Event::Kind::kCall,
                 .type = instruction.type,
                 .result = instruction.result,
                 .extension = instruction.extension,
                 .call = &instruction};
  for (const Value &argument : instruction.operands) {
    event.extensions.push_back(argument.extension);
  }
  if (instruction.callee.kind == Value::Kind::kAssembly) {
    event.callee = instruction.callee.name;
  } else if (instruction.callee.kind == Value::Kind::kGlobal) {
    event.callee = program_.OldName(machine.version, instruction.callee.name);
  } else {
    event.callee_address = Evaluate(machine, instruction.callee);
    const Frame &frame = machine.frames.back();
    event.allocator = program_.FindAllocator(
        frame.function->blocks[frame.block], instruction);
  }
  event.arguments = EvaluateAll(machine, instruction.operands);
  if (event.allocator != nullptr && event.allocator->sizes.empty()) {
    event.allocator = nullptr;
    event.is_release = true;
  }
  if (event.allocator != nullptr) {
    event.asked = event.arguments;
    for (size_t i : event.allocator->sizes) {
      if (i >= event.arguments.size() || !IsConstant(event.arguments[i])) {
        continue;
      }
      TermRef &argument = event.arguments[i];
      argument = terms_.Constant(
          argument->width, program_.OldSize(machine.version, argument->value));
    }
  }
  return event;
}

absl::Status Runner::Go(Machine &machine, const std::string &label) {
  if (++machine.blocks >
      (IsPredicate(machine) ? kMostBlocksOfPredicate : kMostBlocks)) {
    return OutOfRangeErrorBuilder()
           << "a loop that the versions do not share, at " << Place(machine);
  }
  Frame &frame = machine.frames.back();
  const std::string &from = frame.function->blocks[frame.block].name;
  size_t block = frame.function->block_index.at(label);
  // All read before any is set.
  std::vector<std::pair<std::string, TermRef>> phis;
  const std::vector<Instruction> &to =
      frame.function->blocks[block].instructions;
  for (size_t i = 0; to[i].code == Code::kPhi; ++i) {
    const Instruction &instruction = to[i];
    auto label_at = absl::c_find(instruction.labels, from);
    auto of_label = static_cast<size_t>(label_at - instruction.labels.begin());
    TermRef value = Evaluate(machine, instruction.operands.at(of_label));
    if (IsOfField(value)) {
      return UnimplementedErrorBuilder()
             << "the address of a field goes further";
    }
    phis.emplace_back(instruction.result, Flagged(instruction, value));
  }
  frame.block = block;
  frame.next = phis.size();
  for (const auto &[name, value] : phis) {
    frame.registers.insert_or_assign(name, value);
  }
  return absl::OkStatus();
}

absl::StatusOr<std::vector<std::pair<std::string, Path>>> Runner::Ways(
    const Machine &machine, Path path, const Instruction &instruction) {
  std::vector<std::pair<std::string, Path>> taken;
  // On a way that no input takes there is none.
  if (absl::c_any_of(path.facts, IsFalse)) return taken;
  if (instruction.operands.empty()) {
    taken.emplace_back(instruction.labels[0], std::move(path));
    return taken;
  }
  std::vector<TermRef> operands = EvaluateAll(machine, instruction.operands);
  // Each condition with its label, in order; the last holds if none else does.
  std::vector<std::pair<TermRef, std::string_view>> ways;
  if (instruction.code == Code::kBranch) {
    ways.emplace_back(operands[0], instruction.labels[0]);
    ways.emplace_back(terms_.Bool(true), instruction.labels[1]);
  } else {
    for (size_t i = 1; i < operands.size(); ++i) {
      ways.emplace_back(terms_.Equal(operands[0], operands[i]),
                        instruction.labels[i]);
    }
    ways.emplace_back(terms_.Bool(true), instruction.labels[0]);
  }
  for (size_t i = 0;; ++i) {
    const auto &[condition, label] = ways[i];
    std::optional<bool> known = Decide(path, condition);
    if (!known.has_value() && machine.version == kNow) {
      ASSIGN_OR_RETURN(bool holds, oracle_.Proves(path, condition));
      if (holds) {
        known = true;
      } else {
        ASSIGN_OR_RETURN(bool fails,
                         oracle_.Proves(path, terms_.Not(condition)));
        if (fails) known = false;
      }
    }
    if (known == false) continue;
    if (known == true) {
      taken.emplace_back(label, std::move(path));
      break;
    }
    Path here = path;
    Assume(here, condition, true);
    taken.emplace_back(label, std::move(here));
    Assume(path, condition, false);
  }
  return taken;
}

absl::StatusOr<std::vector<TermRef>> Runner::ArgumentsOf(
    const Machine &machine, const Function &predicate) {
  const Frame &frame = machine.frames.back();
  std::vector<TermRef> arguments;
  for (const Value &parameter : predicate.parameters) {
    std::string name = absl::StrCat(parameter.name, ".addr");
    if (!frame.registers.contains(name)) name = parameter.name;
    auto found = frame.registers.find(name);
    if (found == frame.registers.end()) {
      return InvalidArgumentErrorBuilder()
             << "no " << parameter.name << " for " << predicate.name << " at "
             << Place(machine);
    }
    TermRef value = found->second;
    auto pointee = frame.pointees.find(name);
    bool is_variable = pointee != frame.pointees.end() &&
                       value->op == Op::kSymbol && value->name.starts_with('&');
    if (is_variable && IsScalar(pointee->second)) {
      auto variable = frame.variables.find(name);
      value = terms_.Load(
          variable == frame.variables.end() ? machine.memory
                                            : variable->second.content,
          variable == frame.variables.end() ? value
                                            : terms_.Constant(kAddress, 0),
          static_cast<int>(SizeOf(pointee->second)) * kByte);
    }
    if (value->width != WidthOf(Known(parameter.type))) {
      return InvalidArgumentErrorBuilder()
             << parameter.name << " has another type in " << predicate.name;
    }
    arguments.push_back(value);
  }
  return arguments;
}

absl::StatusOr<std::vector<TermRef>> Runner::ArgumentsOf(
    const Function &function, const std::vector<TermRef> &arguments,
    const Function &predicate) {
  std::vector<TermRef> given;
  for (const Value &parameter : predicate.parameters) {
    auto named = absl::c_find_if(function.parameters, [&](const Value &other) {
      return other.name == parameter.name;
    });
    auto i = static_cast<size_t>(named - function.parameters.begin());
    if (i >= arguments.size()) {
      return InvalidArgumentErrorBuilder()
             << "no " << parameter.name << " for " << predicate.name
             << " at a call of " << function.name;
    }
    if (arguments[i]->width != WidthOf(Known(parameter.type))) {
      return InvalidArgumentErrorBuilder()
             << parameter.name << " has another type in " << predicate.name;
    }
    given.push_back(arguments[i]);
  }
  return given;
}

absl::Status Runner::Ask(const Machine &machine, Path path,
                         const Function &predicate,
                         std::vector<TermRef> arguments, Answered next) {
  Machine asked = machine;
  asked.blocks = 0;
  Frame frame = {.function = &predicate, .is_predicate = true};
  for (size_t i = 0; i < arguments.size(); ++i) {
    frame.registers.insert_or_assign(predicate.parameters[i].name,
                                     arguments[i]);
  }
  asked.frames.push_back(std::move(frame));
  return Run(
      std::move(asked), std::move(path),
      [&](const Machine &, Path after, const Event &event) -> absl::Status {
        if (event.kind != Event::Kind::kReturn || event.value == nullptr) {
          return InvalidArgumentErrorBuilder()
                 << predicate.name << " is no predicate";
        }
        return next(
            std::move(after),
            terms_.Not(terms_.Equal(Known(event.value),
                                    terms_.Constant(event.value->width, 0))));
      });
}

void Runner::ClearField(Machine &machine, size_t field, TermRef address,
                        std::span<const Program::Span> spans) {
  TermRef zero = terms_.Constant(program_.fields()[field].cell, 0);
  for (const Program::Span &span : spans) {
    TermRef at = terms_.AddConstant(address, span.offset);
    TermRef &memory = machine.fields[field];
    memory = span.size == 1
                 ? terms_.Store(memory, at, zero)
                 : terms_.Fill(memory, at, terms_.Constant(kAddress, span.size),
                               zero);
  }
}

const Term *absl_nullable Runner::Leave(Machine &machine,
                                        const Instruction &instruction) {
  const Frame &frame = machine.frames.back();
  const Term *value = nullptr;
  if (!instruction.operands.empty()) {
    value = Evaluate(machine, instruction.operands[0]);
  }
  // What was on the stack is gone.
  for (const std::string &name : program_.Escaping(*frame.function)) {
    TermRef address = frame.registers.at(name);
    TermRef size = terms_.Constant(kAddress, SizeOf(frame.pointees.at(name)));
    machine.memory =
        terms_.Fill(machine.memory, address, size, terms_.Constant(kByte, 0));
    ++machine.lives[address->name];
  }
  return value;
}

absl::Status Runner::GoIn(Machine &machine, Path &path, const Function &callee,
                          const Event &event, const Instruction &call) {
  Frame inner = {.function = &callee};
  if (event.arguments.size() != callee.parameters.size()) {
    return UnimplementedErrorBuilder()
           << callee.name << " followed into, which names not all it is given";
  }
  for (const Value &parameter : callee.parameters) {
    if (absl::c_any_of(parameter.promises, [](const std::string &promise) {
          return promise.starts_with("byval");
        })) {
      return UnimplementedErrorBuilder()
             << callee.name << " followed into, which is given a copy";
    }
  }
  RETURN_IF_ERROR(PromisedOfCall(machine, path, event, callee.attributes));
  RETURN_IF_ERROR(PromisedOfCall(machine, path, event, call.attributes));
  for (size_t i = 0; i < event.arguments.size(); ++i) {
    RETURN_IF_ERROR(Promised(machine, path, event.arguments[i],
                             callee.parameters[i].promises));
    RETURN_IF_ERROR(
        Promised(machine, path, event.arguments[i], call.operands[i].promises));
    inner.registers.insert_or_assign(callee.parameters[i].name,
                                     event.arguments[i]);
  }
  machine.frames.push_back(std::move(inner));
  return absl::OkStatus();
}

// NOLINTBEGIN(misc-no-recursion): each level is one more way at a branch.
absl::Status Runner::Run(Machine machine, Path path, Next next) {
  for (;;) {
    Frame &frame = machine.frames.back();
    const Instruction &instruction =
        frame.function->blocks[frame.block].instructions[frame.next++];
    RETURN_IF_ERROR(KeepsFields(machine, instruction));
    if (instruction.code == Code::kBranch ||
        instruction.code == Code::kSwitch) {
      if (machine.blocks % kBlocksUntilAsked == 0 && !IsPredicate(machine)) {
        ASSIGN_OR_RETURN(bool never, oracle_.Proves(path, terms_.Bool(false)));
        if (never) return absl::OkStatus();
      }
      ASSIGN_OR_RETURN(auto ways,
                       Ways(machine, std::exchange(path, {}), instruction));
      bool goes_on = false;
      for (size_t i = 0; i < ways.size(); ++i) {
        bool is_last = i + 1 == ways.size();
        Machine there =
            is_last ? std::exchange(machine, Machine{.version = machine.version,
                                                     .memory = machine.memory})
                    : machine;
        RETURN_IF_ERROR(Go(there, ways[i].first));
        const Frame &at = there.frames.back();
        if (!IsPredicate(there) &&
            oracle_.IsPlace(there.version, *at.function, at.block)) {
          std::string place = Place(there);
          RETURN_IF_ERROR(
              next(std::move(there), std::move(ways[i].second),
                   {.kind = Event::Kind::kPlace, .place = std::move(place)}));
        } else if (is_last) {
          machine = std::move(there);
          path = std::move(ways[i].second);
          goes_on = true;
        } else {
          RETURN_IF_ERROR(
              Run(std::move(there), std::move(ways[i].second), next));
        }
      }
      if (!goes_on) return absl::OkStatus();
      continue;
    }
    if (instruction.code == Code::kUnreachable) {
      return next(std::move(machine), std::move(path),
                  {.kind = Event::Kind::kImpossible});
    }
    if (instruction.code == Code::kReturn) {
      const Term *value = Leave(machine, instruction);
      if (machine.frames.size() == 1 || frame.is_predicate) {
        return next(std::move(machine), std::move(path),
                    {.kind = Event::Kind::kReturn, .value = value});
      }
      if (value != nullptr) {
        RETURN_IF_ERROR(
            Promised(machine, path, value, frame.function->promises));
      }
      machine.frames.pop_back();
      Frame &caller = machine.frames.back();
      const Instruction &call =
          caller.function->blocks[caller.block].instructions[caller.next - 1];
      if (value != nullptr) {
        RETURN_IF_ERROR(Promised(machine, path, value, call.promises));
        // Without a name nobody reads it.
        caller.registers.insert_or_assign(call.result, value);
      }
      continue;
    }
    if (instruction.code == Code::kCall) {
      if (IsIntrinsic(instruction.callee.name)) {
        RETURN_IF_ERROR(Intrinsic(machine, path, instruction));
        continue;
      }
      Event event = Call(machine, instruction);
      const Function *callee =
          event.callee.empty()
              ? nullptr
              : program_.FindFunction(machine.version, event.callee);
      if (callee != nullptr && !callee->blocks.empty() &&
          (IsPredicate(machine) ||
           program_.IsInlined(
               event.callee,
               program_.OldName(machine.version,
                                machine.frames[0].function->name)))) {
        RETURN_IF_ERROR(GoIn(machine, path, *callee, event, instruction));
        continue;
      }
      return next(std::move(machine), std::move(path), std::move(event));
    }
    RETURN_IF_ERROR(Step(machine, path, instruction));
  }
}
// NOLINTEND(misc-no-recursion)

}  // namespace bedrock
