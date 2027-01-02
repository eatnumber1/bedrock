// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/equivalence/stand_ins.h"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/nullability.h"
#include "absl/container/btree_set.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/strip.h"
#include "bedrock/equivalence/ir.h"
#include "bedrock/status.h"

namespace bedrock {
namespace {

struct StandIn {
  std::string name;
  Instruction assembly;
};

bool IsAssembly(const Instruction &instruction) {
  return instruction.callee.kind == Value::Kind::kAssembly;
}

bool AreAlike(const Value &a, const Value &b) {
  return ArePassedAlike(Known(a.type), Known(b.type));
}

// Whether both are the same text of the same operands. The promises of an
// operand say how large what it points to is.
bool AreSame(const Instruction &a, const Instruction &b) {
  return a.callee.name == b.callee.name &&
         ArePassedAlike(Known(a.type), Known(b.type)) &&
         absl::c_equal(a.operands, b.operands,
                       [](const Value &x, const Value &y) {
                         return AreAlike(x, y) && x.promises == y.promises;
                       });
}

std::vector<const Instruction *absl_nonnull> AllOf(const Function &function) {
  std::vector<const Instruction *absl_nonnull> all;
  for (const Block &block : function.blocks) {
    for (const Instruction &each : block.instructions) all.push_back(&each);
  }
  return all;
}

bool AreOfOneName(const Value &a, const Value &b) {
  return a.kind == b.kind && a.name == b.name;
}

// The name of what `value` is a copy of: clang stores each parameter in a place
// of its own, and loads it from there. Of anything else its own name.
std::string SourceOf(const Value &value, const Function &function) {
  std::vector<const Instruction *absl_nonnull> all = AllOf(function);
  auto load = absl::c_find_if(all, [&](const Instruction *absl_nonnull each) {
    return each->code == Code::kLoad && each->result == value.name;
  });
  if (load == all.end()) return value.name;
  const Value &place = (*load)->operands.front();
  std::erase_if(all, [&](const Instruction *absl_nonnull each) {
    return each->code != Code::kStore ||
           !AreOfOneName(each->operands.back(), place);
  });
  // A variable of the program may have the name of a parameter.
  bool is_copy = all.size() == 1 &&
                 all.front()->operands.front().kind == Value::Kind::kRegister;
  return is_copy ? all.front()->operands.front().name : value.name;
}

// Whether the text is given the parameters of `function`, each once and in
// their order. Only then is a proof about the function one about the text:
// operands of one type could be exchanged.
bool HasOperandsInOrder(const Instruction &assembly, const Function &function) {
  return absl::c_equal(assembly.operands, function.parameters,
                       [&](const Value &operand, const Value &parameter) {
                         return operand.kind == Value::Kind::kRegister &&
                                SourceOf(operand, function) == parameter.name;
                       });
}

absl::StatusOr<StandIn> StandInOf(const Module &program, std::string_view name,
                                  const Function &function) {
  std::vector<const Instruction *absl_nonnull> all = AllOf(function);
  std::erase_if(all, [](const Instruction *absl_nonnull each) {
    return !IsAssembly(*each);
  });
  if (all.size() != 1) {
    return InvalidArgumentErrorBuilder()
           << function.name << " has " << all.size() << " texts in assembly";
  }
  const Instruction &assembly = *all.front();
  if (!HasOperandsInOrder(assembly, function)) {
    return InvalidArgumentErrorBuilder()
           << function.name << " does not give its assembly what it is given, "
           << "each once and in that order";
  }
  auto found = program.functions.find(absl::StrCat(kStandInOf, name));
  if (found == program.functions.end() || found->second.blocks.empty() ||
      !ArePassedAlike(Known(found->second.result), Known(assembly.type)) ||
      !absl::c_equal(assembly.operands, found->second.parameters, AreAlike)) {
    return InvalidArgumentErrorBuilder()
           << "no " << kStandInOf << name
           << " that is given and gives back what its assembly is and does";
  }
  return StandIn{.name = std::string(name), .assembly = assembly};
}

// Adds to `used` those that `function` calls then.
void UseIn(Function &function, const std::vector<StandIn> &stand_ins,
           absl::btree_set<std::string> &used) {
  auto replace = [&](Instruction &instruction) {
    auto found = absl::c_find_if(stand_ins, [&](const StandIn &each) {
      return IsAssembly(instruction) && AreSame(each.assembly, instruction);
    });
    if (found == stand_ins.end()) return;
    instruction.callee = {.kind = Value::Kind::kGlobal,
                          .name = absl::StrCat(kStandInOf, found->name)};
    for (Value &operand : instruction.operands) operand.promises.clear();
    used.insert(found->name);
  };
  for (Block &block : function.blocks) {
    absl::c_for_each(block.instructions, replace);
  }
}

}  // namespace

absl::Status UseStandIns(Module &program) {
  std::vector<StandIn> stand_ins;
  for (const auto &[symbol, function] : program.functions) {
    std::string_view name = symbol;
    if (!absl::ConsumePrefix(&name, kAssemblyOf)) continue;
    ASSIGN_OR_RETURN(StandIn each, StandInOf(program, name, function));
    stand_ins.push_back(std::move(each));
  }
  for (const StandIn &each : stand_ins) {
    program.functions.erase(absl::StrCat(kAssemblyOf, each.name));
  }
  for (auto &[name, function] : program.functions) {
    UseIn(function, stand_ins, program.stand_ins);
  }
  for (const StandIn &each : stand_ins) {
    if (!program.stand_ins.contains(each.name)) {
      program.functions.erase(absl::StrCat(kStandInOf, each.name));
    }
  }
  return absl::OkStatus();
}

}  // namespace bedrock
