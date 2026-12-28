// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/equivalence/mutant.h"

#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/functional/any_invocable.h"
#include "absl/strings/str_cat.h"
#include "bedrock/equivalence/ir.h"

namespace bedrock {

namespace {

// Each word with the one that is put for it.
constexpr std::array<std::pair<std::string_view, std::string_view>, 20>
    kOthers = {
        {{"add", "sub"},  {"sub", "add"},   {"mul", "add"}, {"shl", "lshr"},
         {"lshr", "shl"}, {"ashr", "lshr"}, {"and", "or"},  {"or", "and"},
         {"xor", "or"},   {"udiv", "urem"}, {"eq", "ne"},   {"ne", "eq"},
         {"ult", "ule"},  {"ule", "ult"},   {"ugt", "uge"}, {"uge", "ugt"},
         {"slt", "sle"},  {"sle", "slt"},   {"sgt", "sge"}, {"sge", "sgt"}}};

// Whether a constant of the instruction is a number of the program, not a
// member or a size that its types give.
bool HasNumbers(const Instruction &instruction) {
  constexpr std::array kWithNumbers = {
      Code::kStore,  Code::kBinary, Code::kCompare, Code::kCall,
      Code::kReturn, Code::kSwitch, Code::kSelect,  Code::kPhi};
  if (instruction.code == Code::kAddress) {
    return instruction.type->kind != Type::Kind::kStruct;
  }
  return absl::c_linear_search(kWithNumbers, instruction.code);
}

}  // namespace

std::vector<Mutant> MutantsOf(const Function &function) {
  std::vector<Mutant> mutants;
  for (size_t b = 0; b < function.blocks.size(); ++b) {
    const Block &block = function.blocks[b];
    for (size_t i = 0; i < block.instructions.size(); ++i) {
      const Instruction &instruction = block.instructions[i];
      auto add = [&, b](
                     std::string_view what,
                     absl::AnyInvocable<void(std::vector<Instruction> &) const>
                         change) {
        mutants.push_back(
            {.name = absl::StrCat(block.name, " ", i, ": ", what),
             .change = [b, act = std::move(change)](Function &changed) {
               act(changed.blocks[b].instructions);
             }});
      };
      for (const auto &[word, other] : kOthers) {
        if (instruction.word != word) continue;
        add(absl::StrCat(word, " is ", other), [i, other](auto &all) {
          all[i].word = std::string(other);
          // What the compiler knew of the old operation.
          all[i].no_signed_wrap = all[i].no_unsigned_wrap = false;
          all[i].is_exact = false;
        });
      }
      for (size_t o = 0; o < instruction.operands.size(); ++o) {
        const Value &operand = instruction.operands[o];
        if (operand.kind != Value::Kind::kNumber || !HasNumbers(instruction) ||
            Known(operand.type)->kind != Type::Kind::kInteger) {
          continue;
        }
        add(absl::StrCat(operand.number, " is one more"), [i, o](auto &all) {
          Value &number = all[i].operands[o];
          number.number =
              number.type->bits == 1 ? 1 - number.number : number.number + 1;
        });
      }
      if (instruction.code == Code::kBranch && instruction.labels.size() == 2) {
        add("the branch goes the other way",
            [i](auto &all) { std::swap(all[i].labels[0], all[i].labels[1]); });
      }
      if (instruction.code == Code::kStore) {
        add("the store is left out", [i](auto &all) {
          all.erase(all.begin() + static_cast<std::ptrdiff_t>(i));
        });
      }
    }
  }
  return mutants;
}

Module OnlyFor(const Module &module, std::vector<std::string> open) {
  absl::btree_set<std::string> kept;
  auto look = [&](const Value &value) {
    if (value.kind == Value::Kind::kGlobal) open.push_back(value.name);
  };
  while (!open.empty()) {
    std::string name = std::move(open.back());
    open.pop_back();
    if (!kept.insert(name).second) continue;
    if (auto global = module.globals.find(name);
        global != module.globals.end()) {
      for (const auto &[offset, address] : global->second.addresses) {
        look(address);
      }
    }
    auto found = module.functions.find(name);
    if (found == module.functions.end()) continue;
    for (const Block &block : found->second.blocks) {
      for (const Instruction &instruction : block.instructions) {
        look(instruction.callee);
        absl::c_for_each(instruction.operands, look);
      }
    }
  }
  Module only = module;
  absl::erase_if(only.functions, [&](const auto &named) {
    return !kept.contains(named.first);
  });
  return only;
}

}  // namespace bedrock
