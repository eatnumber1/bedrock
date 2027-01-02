// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/equivalence/lent.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/nullability.h"
#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/container/flat_hash_map.h"
#include "absl/container/flat_hash_set.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "bedrock/equivalence/intrinsics.h"
#include "bedrock/equivalence/ir.h"

namespace bedrock {
namespace {

// source: LLVM's getelementptr of a member: the address of the struct, 0, and
// the number of the member.
constexpr size_t kMemberOperands = 3;

// An instruction, and the function that it is in.
struct Place {
  const Function *absl_nonnull function;
  const Instruction *absl_nonnull instruction;
};

// Where an address is from, as a function sees it.
struct Source {
  enum class Kind : uint8_t { kUnknown, kParameter, kVariable };
  Kind kind = Kind::kUnknown;
  size_t parameter = 0;
  std::string_view variable = {};

  friend bool operator==(const Source &a, const Source &b) = default;
};

// A member of the struct that lies at `source`.
struct Member {
  TypeRef type;
  Source source = {};
  uint64_t number = 0;
};

bool IsPointer(const Value &value) {
  return Known(value.type)->kind == Type::Kind::kPointer;
}

bool IsByteCopy(const Value &parameter) {
  return absl::c_any_of(parameter.promises, [](std::string_view promise) {
    return promise.starts_with("byval");
  });
}

// What makes each register of a function, and what its variables hold.
class Registers {
 public:
  explicit Registers(const Function &function) {
    for (size_t i = 0; i < function.parameters.size(); ++i) {
      const Value &parameter = function.parameters[i];
      // Of a copy that it is given, the function has the variable.
      sources_[parameter.name] =
          IsByteCopy(parameter)
              ? Source{.kind = Source::Kind::kVariable,
                       .variable = parameter.name}
              : Source{.kind = Source::Kind::kParameter, .parameter = i};
    }
    for (const Block &block : function.blocks) {
      for (const Instruction &instruction : block.instructions) {
        if (!instruction.result.empty()) {
          makers_.emplace(instruction.result, &instruction);
        }
        if (instruction.code == Code::kAlloca) {
          sources_[instruction.result] = {.kind = Source::Kind::kVariable,
                                          .variable = instruction.result};
        }
        ReadUses(instruction);
      }
    }
  }

  // With `goes_on`, `value` may also be the address of a part of what lies at
  // the source.
  Source SourceOf(const Value &value, bool goes_on) const {
    const Value *absl_nonnull from = &value;
    // In code that nothing comes to, a register may be made from itself.
    for (size_t left = makers_.size() + 1;
         left > 0 && from->kind == Value::Kind::kRegister; --left) {
      auto source = sources_.find(from->name);
      if (source != sources_.end()) return source->second;
      const Instruction &maker = *makers_.at(from->name);
      if (maker.code == Code::kAddress && goes_on) {
        from = &maker.operands.front();
      } else if (maker.code == Code::kLoad && IsKept(maker.operands[0])) {
        from = stored_.at(maker.operands[0].name)[0];
      } else {
        break;
      }
    }
    return {};
  }

  std::optional<Member> MemberAt(const Value &address) const {
    auto maker = makers_.find(address.name);
    if (address.kind != Value::Kind::kRegister || maker == makers_.end() ||
        maker->second->code != Code::kAddress) {
      return std::nullopt;
    }
    const Instruction &step = *maker->second;
    if (step.operands.size() != kMemberOperands ||
        Known(step.type)->kind != Type::Kind::kStruct ||
        step.operands[1].number != 0) {
      return std::nullopt;
    }
    return Member{.type = Known(step.type),
                  .source = SourceOf(step.operands[0], /*goes_on=*/false),
                  .number = step.operands[2].number};
  }

 private:
  // Notes what is stored in a variable, and which are used for more than to
  // load and to store.
  void ReadUses(const Instruction &instruction) {
    if (instruction.code == Code::kStore) {
      Share(instruction.operands[0]);
      const Value &address = instruction.operands[1];
      if (address.kind != Value::Kind::kRegister) return;
      stored_[address.name].push_back(&instruction.operands.front());
      return;
    }
    if (instruction.code == Code::kLoad ||
        (instruction.code == Code::kCall &&
         KeepsNothing(instruction.callee.name))) {
      return;
    }
    for (const Value &operand : instruction.operands) Share(operand);
  }
  // NOLINTNEXTLINE(misc-no-recursion): it goes as deep as values are in values.
  void Share(const Value &value) {
    if (value.kind == Value::Kind::kRegister) shared_.insert(value.name);
    for (const Value &element : value.elements) Share(element);
  }
  // Whether it is a variable that holds one address as long as it has any.
  bool IsKept(const Value &variable) const {
    auto maker = makers_.find(variable.name);
    auto stored = stored_.find(variable.name);
    return variable.kind == Value::Kind::kRegister && maker != makers_.end() &&
           maker->second->code == Code::kAlloca &&
           !shared_.contains(variable.name) && stored != stored_.end() &&
           stored->second.size() == 1 && IsPointer(*stored->second[0]);
  }

  // Where the registers are from that no other register makes.
  absl::flat_hash_map<std::string_view, Source> sources_;
  absl::flat_hash_map<std::string_view, const Instruction *absl_nonnull>
      makers_;
  absl::flat_hash_map<std::string_view, std::vector<const Value *absl_nonnull>>
      stored_;
  // The registers that are an operand of something else, or are stored.
  absl::flat_hash_set<std::string_view> shared_;
};

bool IsCoroutine(const Function &function) {
  return absl::c_any_of(function.blocks, [](const Block &block) {
    return absl::c_any_of(block.instructions, [](const Instruction &each) {
      return each.code == Code::kCall &&
             each.callee.name.starts_with("llvm.coro.id");
    });
  });
}

class Lending {
 public:
  explicit Lending(const Module &module) : module_(module) {
    assemblies_.insert(module.assembly);
    for (const Constructor &each : module.constructors) {
      elsewhere_.insert(each.function);
    }
    for (const auto &[name, global] : module.globals) {
      for (const auto &[offset, address] : global.addresses) {
        elsewhere_.insert(address.name);
      }
    }
    for (const auto &[name, function] : module.functions) {
      for (const Block &block : function.blocks) {
        for (const Instruction &instruction : block.instructions) {
          ReadInstruction({.function = &function, .instruction = &instruction});
        }
      }
    }
  }

  Loans Read() {
    for (const auto &[name, places] : stores_) {
      if (IsElsewhere(name)) continue;
      found_ = {};
      seen_.clear();
      if (!absl::c_all_of(places, [&](const Place &place) {
            return AddLendersAt(place);
          })) {
        continue;
      }
      loans_.lenders[name] = std::move(found_.lenders);
      loans_.assumed.merge(found_.assumed);
    }
    loans_.assumed.merge(OnlyDefinitions(module_));
    return std::move(loans_);
  }

 private:
  // What is found of the function that is being asked for.
  struct Found {
    absl::btree_set<std::string> lenders = {};
    absl::btree_set<std::string> assumed = {};
  };

  void ReadInstruction(const Place &place) {
    const Instruction &instruction = *place.instruction;
    for (size_t i = 0; i < instruction.operands.size(); ++i) {
      const Value &operand = instruction.operands[i];
      bool is_stored = instruction.code == Code::kStore && i == 0 &&
                       operand.kind == Value::Kind::kGlobal &&
                       operand.number == 0;
      if (is_stored && module_.functions.contains(operand.name)) {
        stores_[operand.name].push_back(place);
      } else {
        AddElsewhere(operand);
      }
    }
    if (instruction.code != Code::kCall) return;
    const Value &callee = instruction.callee;
    if (callee.kind == Value::Kind::kGlobal) {
      calls_[callee.name].push_back(place);
    } else if (callee.kind == Value::Kind::kAssembly) {
      assemblies_.insert(callee.name);
    }
  }
  // NOLINTNEXTLINE(misc-no-recursion): it goes as deep as values are in values.
  void AddElsewhere(const Value &value) {
    if (value.kind == Value::Kind::kGlobal) elsewhere_.insert(value.name);
    for (const Value &element : value.elements) AddElsewhere(element);
  }
  // Whether the address of a function is anywhere but where it is stored.
  bool IsElsewhere(std::string_view name) const {
    return elsewhere_.contains(name) ||
           absl::c_any_of(assemblies_, [&](std::string_view text) {
             return absl::StrContains(text, name);
           });
  }
  const Registers &RegistersOf(const Function &function) {
    auto found = registers_.find(&function);
    if (found == registers_.end()) {
      found = registers_.emplace(&function, Registers(function)).first;
    }
    return found->second;
  }

  // The one value that is stored in another member of the struct of `member`, a
  // pointer. None if there is something else that a caller could take for it:
  // another store, or what was there before, if one is stored without the
  // other.
  const Value *absl_nullable StoredBeside(const Place &place,
                                          const Member &member) {
    const Value *absl_nullable beside = nullptr;
    for (const Block &block : place.function->blocks) {
      for (const Instruction &each : block.instructions) {
        if (each.code != Code::kStore || &each == place.instruction) continue;
        std::optional<Member> other =
            RegistersOf(*place.function).MemberAt(each.operands[1]);
        if (!other.has_value() || other->type != member.type ||
            other->source != member.source) {
          continue;
        }
        if (beside != nullptr || !IsPointer(each.operands[0]) ||
            other->number == member.number ||
            !AreTogether(place, member, block, each)) {
          return nullptr;
        }
        beside = &each.operands.front();
      }
    }
    return beside;
  }

  // Whether `block` stores at both places of `member`, `a` and that of `place`,
  // and nobody who has the struct may run between them.
  bool AreTogether(const Place &place, const Member &member, const Block &block,
                   const Instruction &a) {
    const Registers &registers = RegistersOf(*place.function);
    bool is_between = false;
    for (const Instruction &each : block.instructions) {
      bool is_one = &each == &a || &each == place.instruction;
      if (is_one && is_between) return true;
      is_between = is_between || is_one;
      if (!is_between || each.code != Code::kCall) continue;
      if (!StaysInside(each) ||
          absl::c_any_of(each.operands, [&](const Value &given) {
            return registers.SourceOf(given, /*goes_on=*/true) == member.source;
          })) {
        return false;
      }
    }
    return false;
  }

  // Whether `call` runs only functions of the program that are called by name.
  bool StaysInside(const Instruction &call) const {
    absl::flat_hash_set<const Function *absl_nonnull> seen;
    std::vector<const Value *absl_nonnull> open = {&call.callee};
    while (!open.empty()) {
      const Value &callee = *open.back();
      open.pop_back();
      // A register may have the name of a function.
      if (callee.kind != Value::Kind::kGlobal) return false;
      if (RunsLlvmAlone(callee.name)) continue;
      auto found = module_.functions.find(callee.name);
      if (found == module_.functions.end() || found->second.blocks.empty()) {
        return false;
      }
      if (seen.insert(&found->second).second) AddCallees(found->second, open);
    }
    return true;
  }
  static void AddCallees(const Function &function,
                         std::vector<const Value *absl_nonnull> &to) {
    for (const Block &block : function.blocks) {
      for (const Instruction &each : block.instructions) {
        if (each.code == Code::kCall) to.push_back(&each.callee);
      }
    }
  }

  // Adds who has the variable whose address is stored beside that of a function
  // at `place`. False if that is not known.
  bool AddLendersAt(const Place &place) {
    const Registers &registers = RegistersOf(*place.function);
    std::optional<Member> member =
        registers.MemberAt(place.instruction->operands[1]);
    if (!member.has_value() || member->type->name.empty() ||
        member->source.kind == Source::Kind::kUnknown) {
      return false;
    }
    const Value *absl_nullable beside = StoredBeside(place, *member);
    found_.assumed.insert(absl::StrCat("lent ", member->type->name));
    return beside != nullptr && AddLenders(*place.function, *beside);
  }

  // Adds who has the variable that `address` is of, in `function`.
  // NOLINTNEXTLINE(misc-no-recursion): it goes as deep as functions are called.
  bool AddLenders(const Function &function, const Value &address) {
    Source source = RegistersOf(function).SourceOf(address, /*goes_on=*/true);
    if (source.kind == Source::Kind::kVariable) {
      found_.lenders.insert(function.name);
      return !IsCoroutine(function);
    }
    if (source.kind != Source::Kind::kParameter) return false;
    if (!seen_.emplace(&function, source.parameter).second) return true;
    auto calls = calls_.find(function.name);
    if (calls == calls_.end() || IsElsewhere(function.name) ||
        stores_.contains(function.name)) {
      return false;
    }
    if (!function.is_internal) {
      found_.assumed.insert(absl::StrCat("callers ", function.name));
    }
    // NOLINTNEXTLINE(misc-no-recursion): it follows the calls.
    return absl::c_all_of(calls->second, [&](const Place &call) {
      const std::vector<Value> &operands = call.instruction->operands;
      return source.parameter < operands.size() &&
             AddLenders(*call.function, operands[source.parameter]);
    });
  }

  const Module &module_;
  absl::btree_set<std::string_view> assemblies_;
  // Where the address of a function is stored, and where one is called by its
  // name. What is named in any other way is in `elsewhere_`.
  absl::btree_map<std::string, std::vector<Place>> stores_;
  absl::flat_hash_map<std::string_view, std::vector<Place>> calls_;
  absl::flat_hash_set<std::string_view> elsewhere_;
  absl::btree_map<const Function *absl_nonnull, Registers> registers_;
  Found found_;
  // The parameters of functions that have been asked for it.
  absl::flat_hash_set<std::pair<const Function *absl_nonnull, size_t>> seen_;
  Loans loans_;
};

}  // namespace

Loans LoansIn(const Module &module, bool is_whole) {
  if (!is_whole || !module.unread.empty()) return {};
  return Lending(module).Read();
}

}  // namespace bedrock
