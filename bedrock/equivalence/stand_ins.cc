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

// source: stand_ins.h.
constexpr std::string_view kAssembly = "bedrock_assembly_";
constexpr std::string_view kStandIn = "bedrock_stand_in_";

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

absl::StatusOr<StandIn> StandInOf(const Module &program, std::string_view name,
                                  const Function &function) {
  std::vector<const Instruction *absl_nonnull> all;
  for (const Block &block : function.blocks) {
    for (const Instruction &each : block.instructions) {
      if (IsAssembly(each)) all.push_back(&each);
    }
  }
  if (all.size() != 1) {
    return InvalidArgumentErrorBuilder()
           << function.name << " has " << all.size() << " texts in assembly";
  }
  const Instruction &assembly = *all.front();
  auto found = program.functions.find(absl::StrCat(kStandIn, name));
  if (found == program.functions.end() || found->second.blocks.empty() ||
      !ArePassedAlike(Known(found->second.result), Known(assembly.type)) ||
      !absl::c_equal(assembly.operands, found->second.parameters, AreAlike)) {
    return InvalidArgumentErrorBuilder()
           << "no " << kStandIn << name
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
                          .name = absl::StrCat(kStandIn, found->name)};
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
    if (!absl::ConsumePrefix(&name, kAssembly)) continue;
    ASSIGN_OR_RETURN(StandIn each, StandInOf(program, name, function));
    stand_ins.push_back(std::move(each));
  }
  for (const StandIn &each : stand_ins) {
    program.functions.erase(absl::StrCat(kAssembly, each.name));
  }
  for (auto &[name, function] : program.functions) {
    UseIn(function, stand_ins, program.stand_ins);
  }
  for (const StandIn &each : stand_ins) {
    if (!program.stand_ins.contains(each.name)) {
      program.functions.erase(absl::StrCat(kStandIn, each.name));
    }
  }
  return absl::OkStatus();
}

}  // namespace bedrock
