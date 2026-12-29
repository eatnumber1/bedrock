// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/equivalence/property.h"

#include <cstddef>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/no_destructor.h"
#include "absl/base/nullability.h"
#include "absl/container/btree_set.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/strings/strip.h"
#include "bedrock/equivalence/check.h"
#include "bedrock/equivalence/ir.h"
#include "bedrock/equivalence/solver.h"
#include "bedrock/equivalence/spec.h"
#include "bedrock/status.h"

namespace bedrock {
namespace {

// The blocks that a way comes back to.
absl::btree_set<size_t> LoopsOf(const Function &function) {
  absl::btree_set<size_t> loops;
  absl::btree_set<size_t> done;
  // The way to where this is, with which of its next blocks is to come.
  std::vector<std::pair<size_t, size_t>> way = {{0, 0}};
  absl::btree_set<size_t> on_way = {0};
  while (!way.empty()) {
    auto &[block, next] = way.back();
    const std::vector<std::string> &labels =
        function.blocks[block].instructions.back().labels;
    if (next == labels.size()) {
      done.insert(block);
      on_way.erase(block);
      way.pop_back();
      continue;
    }
    size_t to = function.block_index.at(labels[next++]);
    if (on_way.contains(to)) {
      loops.insert(to);
    } else if (!done.contains(to)) {
      way.emplace_back(to, 0);
      on_way.insert(to);
    }
  }
  return loops;
}

absl::Status ReturnTrue(Function &function) {
  for (Block &block : function.blocks) {
    Instruction &last = block.instructions.back();
    if (last.code != Code::kReturn) continue;
    if (last.operands.size() != 1 || last.operands[0].type->bits != 1) {
      return InvalidArgumentErrorBuilder()
             << function.name << " is no property: it returns no bool";
    }
    last.operands[0] = {.kind = Value::Kind::kNumber,
                        .type = last.operands[0].type,
                        .number = 1};
  }
  return absl::OkStatus();
}

absl::Status Follow(const std::string &name, Spec &spec) {
  if (absl::c_linear_search(spec.proved, name)) return absl::OkStatus();
  if (spec.required.contains(name) || spec.cases.contains(name)) {
    return InvalidArgumentErrorBuilder()
           << name << " is followed into, so nothing asks what it requires";
  }
  spec.inlined[name] = {};
  return absl::OkStatus();
}

// Has `spec` say that a proof follows into all but what is proved, and stops at
// loops.
absl::Status FollowAll(const Module &program, Spec &spec) {
  for (const auto &[name, function] : program.functions) {
    if (function.blocks.empty()) continue;
    RETURN_IF_ERROR(Follow(name, spec));
    absl::btree_set<size_t> loops = LoopsOf(function);
    for (size_t i = 0; i < function.blocks.size(); ++i) {
      std::pair at(name, function.blocks[i].name);
      if (!loops.contains(i) && !spec.held.contains(at)) spec.apart.insert(at);
    }
  }
  return absl::OkStatus();
}

// What `parameter` is a copy of, or nothing if the function is given what the
// caller has.
const Type *absl_nullable CopiedType(const Module &program,
                                     const Value &parameter) {
  for (std::string_view promise : parameter.promises) {
    if (!absl::ConsumePrefix(&promise, "byval(%")) continue;
    absl::ConsumeSuffix(&promise, ")");
    auto found = program.structs.find(promise);
    return found == program.structs.end() ? nullptr : found->second;
  }
  return nullptr;
}

// Has `function` make a variable of its own of each struct that it is given a
// copy of: LLVM says that the caller makes it, and nobody sees who did.
void MakeCopies(const Module &program, Function &function) {
  static const absl::NoDestructor<Type> kSize(
      Type{.kind = Type::Kind::kInteger, .bits = 64});
  static const absl::NoDestructor<Type> kBit(
      Type{.kind = Type::Kind::kInteger, .bits = 1});
  std::vector<Instruction> copies;
  for (Value &parameter : function.parameters) {
    const Type *absl_nullable type = CopiedType(program, parameter);
    if (type == nullptr) continue;
    // LLVM's memcpy: to, from, the size, and whether it is volatile.
    Value to = {.kind = Value::Kind::kRegister,
                .type = parameter.type,
                .name = parameter.name};
    parameter.name += " given";
    std::erase_if(parameter.promises, [](std::string_view promise) {
      return promise.starts_with("byval");
    });
    Value from = to;
    from.name = parameter.name;
    copies.push_back({.code = Code::kAlloca, .result = to.name, .type = type});
    copies.push_back(
        {.code = Code::kCall,
         .operands = {to,
                      from,
                      {.kind = Value::Kind::kNumber,
                       .type = kSize.get(),
                       .number = SizeOf(Known(type))},
                      {.kind = Value::Kind::kNumber, .type = kBit.get()}},
         .callee = {.kind = Value::Kind::kGlobal,
                    .name = "llvm.memcpy.p0.p0.i64"}});
  }
  std::vector<Instruction> &first = function.blocks[0].instructions;
  first.insert(first.begin(), std::make_move_iterator(copies.begin()),
               std::make_move_iterator(copies.end()));
}

// Whether what is trusted is what a proof comes to.
absl::Status AreCalled(const Spec &spec, const Module &program) {
  for (const auto &[name, predicates] : spec.trusted) {
    if (!program.functions.contains(name)) {
      return InvalidArgumentErrorBuilder()
             << "no proof comes to " << name << ", which is trusted";
    }
  }
  for (const auto *names :
       {&spec.keeps_none, &spec.changes_given, &spec.changes_none}) {
    for (const std::string &name : *names) {
      if (spec.trusted.contains(name)) continue;
      return InvalidArgumentErrorBuilder() << name << " is not trusted";
    }
  }
  return absl::OkStatus();
}

void AddAssumptions(const Spec &spec, Report &report) {
  for (const auto &[name, predicates] : spec.trusted) {
    report.assumptions.push_back(absl::StrCat(
        name, " returns",
        predicates.empty()
            ? ", and anything may be so then"
            : absl::StrCat(" where ", absl::StrJoin(predicates, " and "),
                           " holds")));
  }
  for (const std::string &name : spec.keeps_none) {
    report.assumptions.push_back(absl::StrCat(
        name, " leaves no address that it is given in the memory"));
  }
  for (const std::string &name : spec.changes_given) {
    report.assumptions.push_back(absl::StrCat(
        name, " changes only the variables that it is given the address of"));
  }
  for (const std::string &name : spec.changes_none) {
    report.assumptions.push_back(absl::StrCat(name, " changes no memory"));
  }
  for (const Field &field : spec.fields) {
    if (!field.range.has_value() && !field.extent.has_value()) continue;
    report.assumptions.push_back(
        absl::StrCat("Member ", field.member, " of ", field.type,
                     " keeps to its limits in the memory that is given"));
  }
}

}  // namespace

absl::StatusOr<Report> Prove(std::string_view program, Spec spec,
                             Solver &solver, const CompareOptions &options) {
  ASSIGN_OR_RETURN(Module known,
                   ParseWhatIsKnown(program, RootsOf(spec), TrustedOf(spec)));
  return Prove(known, std::move(spec), solver, options);
}

absl::StatusOr<Report> Prove(const Module &program, Spec spec, Solver &solver,
                             const CompareOptions &options) {
  if (spec.entries != spec.proved) {
    return InvalidArgumentErrorBuilder()
           << "a specification has either `entry` or `true`";
  }
  // The types of both stay those of `program`.
  Module real = program;
  for (auto &[name, function] : real.functions) {
    if (!function.blocks.empty()) MakeCopies(program, function);
  }
  Module proved = real;
  // Memory has any contents where a proof begins, whatever ran before.
  real.constructors.clear();
  proved.constructors.clear();
  for (const std::string &name : spec.proved) {
    auto found = proved.functions.find(name);
    if (found == proved.functions.end() || found->second.blocks.empty()) {
      return InvalidArgumentErrorBuilder() << "no function " << name;
    }
    RETURN_IF_ERROR(ReturnTrue(found->second));
  }
  RETURN_IF_ERROR(AreCalled(spec, real));
  RETURN_IF_ERROR(FollowAll(real, spec));
  ASSIGN_OR_RETURN(Report report, Compare(real, proved, spec, solver, options));
  AddAssumptions(spec, report);
  return report;
}

}  // namespace bedrock
