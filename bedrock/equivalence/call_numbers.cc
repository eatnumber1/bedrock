// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/equivalence/call_numbers.h"

#include <cstddef>
#include <string_view>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/no_destructor.h"
#include "absl/container/btree_map.h"
#include "absl/container/flat_hash_map.h"
#include "absl/strings/match.h"
#include "bedrock/equivalence/ir.h"
#include "bedrock/equivalence/term.h"

namespace bedrock {
namespace {

// source: the most bits of a constant of term.h, and those of an address.
constexpr int kWord = 64;

// Whether it is one that is calculated here. source: terms of more than `kWord`
// bits are made of several.
bool IsNumber(TypeRef type) {
  return type->kind == Type::Kind::kPointer ||
         (type->kind == Type::Kind::kInteger && type->bits <= kWord);
}

// Whether it says nothing of what is in a variable that it is given. What is
// read before it is stored is nobody's number, so it does not matter where a
// scope begins.
bool LeavesVariables(const Instruction &instruction) {
  return instruction.code == Code::kLoad ||
         absl::StartsWith(instruction.callee.name, "llvm.lifetime.");
}

}  // namespace

CallNumbers::CallNumbers(const Function &function,
                         const std::vector<TermRef> &arguments, Terms &terms)
    : function_(function), terms_(terms) {
  for (size_t i = 0; i < function.parameters.size(); ++i) {
    registers_.emplace(function.parameters[i].name, arguments[i]);
  }
  for (const Block &block : function.blocks) {
    for (const Instruction &each : block.instructions) {
      made_.emplace(each.result, &each);
      if (each.code != Code::kAlloca) continue;
      variables_.try_emplace(each.result);
      own_.insert(each.result);
    }
  }
  AddVariables();
}

void CallNumbers::AddVariables() {
  for (const Block &block : function_.blocks) {
    for (const Instruction &each : block.instructions) {
      const std::vector<Value> &operands = each.operands;
      if (LeavesVariables(each)) continue;
      if (each.code != Code::kStore) {
        absl::c_for_each(operands, [&](const Value &value) { Lose(value); });
        continue;
      }
      Lose(operands[0]);
      auto found = FindVariable(operands[1]);
      if (found == variables_.end()) continue;
      if (found->second.store != nullptr) {
        variables_.erase(found);
        continue;
      }
      found->second = {.store = &each,
                       .is_first = &block == &function_.blocks.front()};
    }
  }
}

absl::flat_hash_map<std::string_view, CallNumbers::Variable>::iterator
CallNumbers::FindVariable(const Value &address) {
  return address.kind == Value::Kind::kRegister ? variables_.find(address.name)
                                                : variables_.end();
}

// NOLINTNEXTLINE(misc-no-recursion): it goes as deep as values are in values.
void CallNumbers::Lose(const Value &value) {
  if (value.kind == Value::Kind::kRegister) {
    variables_.erase(value.name);
    own_.erase(value.name);
  }
  for (const Value &each : value.elements) Lose(each);
}

// NOLINTBEGIN(misc-no-recursion): these go as deep as numbers are made of
// others. What is made of itself, in a loop, is found in registers_.
TermRef CallNumbers::Of(const Value &value) {
  TypeRef type = Known(value.type);
  if (value.kind == Value::Kind::kNumber && IsNumber(type)) {
    return terms_.Constant(type->bits, value.number);
  }
  if (value.kind == Value::Kind::kGlobal) {
    return terms_.AddConstant(terms_.Symbol(kWord, value.name), value.number);
  }
  if (value.kind != Value::Kind::kRegister) {
    return terms_.FreshSymbol(WidthOf(type), "unknown");
  }
  auto known = registers_.find(value.name);
  if (known != registers_.end()) return known->second;
  // It is this one if it is asked for while it is made.
  TermRef unknown = terms_.FreshSymbol(WidthOf(type), value.name);
  registers_.emplace(value.name, unknown);
  if (!IsNumber(type)) return unknown;
  TermRef number = OfInstruction(*made_.at(value.name), unknown);
  registers_.insert_or_assign(value.name, number);
  return number;
}

TermRef CallNumbers::OfInstruction(const Instruction &instruction,
                                   TermRef unknown) {
  const std::vector<Value> &operands = instruction.operands;
  Code code = instruction.code;
  if (code == Code::kLoad) return OfLoad(instruction, unknown);
  if (code == Code::kAddress) return OfStep(instruction);
  if (code == Code::kBinary) return OfBinary(instruction);
  if (code == Code::kCast) return OfCast(instruction, unknown);
  if (code == Code::kSelect) {
    return terms_.Choose(Of(operands[0]), Of(operands[1]), Of(operands[2]));
  }
  // This call gives back what it is given.
  bool is_same = code == Code::kFreeze ||
                 absl::StartsWith(instruction.callee.name, "llvm.expect.");
  return is_same ? Of(operands[0]) : unknown;
}

// What is in a variable on the stack is what was stored there, if that is done
// once in a call. If it may be done again, it may also be from the time before,
// which makes no difference for a constant.
TermRef CallNumbers::OfLoad(const Instruction &load, TermRef unknown) {
  auto found = FindVariable(load.operands[0]);
  if (found == variables_.end() || found->second.store == nullptr) {
    return unknown;
  }
  TermRef stored = Of(found->second.store->operands[0]);
  bool is_same = found->second.is_first || IsConstant(stored);
  return is_same && stored->width == unknown->width ? stored : unknown;
}

TermRef CallNumbers::OfStep(const Instruction &step) {
  TermRef address = Of(step.operands[0]);
  TypeRef type = Known(step.type);
  for (size_t i = 1; i < step.operands.size(); ++i) {
    const Value &index = step.operands[i];
    if (i > 1 && type->kind == Type::Kind::kStruct) {
      address = terms_.AddConstant(address, OffsetOf(type, index.number));
      type = type->members[index.number];
      continue;
    }
    if (i > 1) type = type->members[0];
    TermRef size = terms_.Constant(kWord, SizeOf(type));
    TermRef wide = terms_.SignExtend(Of(index), kWord);
    address = terms_.Add(address, terms_.Multiply(wide, size));
  }
  return address;
}

TermRef CallNumbers::OfCast(const Instruction &cast, TermRef unknown) {
  TermRef value = Of(cast.operands[0]);
  int width = unknown->width;
  if (cast.word == "sext") return terms_.SignExtend(value, width);
  if (cast.word == "zext" || cast.word == "inttoptr") {
    return terms_.ZeroExtend(value, width);
  }
  if (cast.word == "trunc" || cast.word == "ptrtoint") {
    return terms_.Extract(value, 0, width);
  }
  return unknown;
}

TermRef CallNumbers::OfBinary(const Instruction &binary) {
  TermRef a = Of(binary.operands[0]);
  TermRef b = Of(binary.operands[1]);
  if (binary.word == "add") return terms_.Add(a, b);
  if (binary.word == "sub") return terms_.Subtract(a, b);
  if (binary.word == "mul") return terms_.Multiply(a, b);
  // source: LLVM's language, "Binary Operations" and "Bitwise Binary
  // Operations". ir.cc reads no other of whole numbers.
  static const absl::NoDestructor<absl::btree_map<std::string_view, Op>>
      kOperations({{"udiv", Op::kUnsignedDivide},
                   {"urem", Op::kUnsignedRemainder},
                   {"sdiv", Op::kSignedDivide},
                   {"srem", Op::kSignedRemainder},
                   {"and", Op::kAnd},
                   {"or", Op::kOr},
                   {"xor", Op::kXor},
                   {"shl", Op::kShiftLeft},
                   {"lshr", Op::kShiftRight},
                   {"ashr", Op::kArithmeticShiftRight}});
  return terms_.Binary(kOperations->at(binary.word), a, b);
}
// NOLINTEND(misc-no-recursion)

}  // namespace bedrock
