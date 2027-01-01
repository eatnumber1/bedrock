// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/equivalence/property.h"

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <span>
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
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/strings/strip.h"
#include "absl/types/optional_ref.h"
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
    // A name with a colon is in quotes.
    if (absl::ConsumePrefix(&promise, "\"")) {
      absl::ConsumeSuffix(&promise, "\"");
    }
    auto found = program.structs.find(promise);
    return found == program.structs.end() ? nullptr : found->second;
  }
  return nullptr;
}

// Has `function` make a variable of its own of each struct that it is given a
// copy of: LLVM says that the caller makes it, and nobody sees who did.
void MakeCopies(const Module &program, Function &function) {
  // LLVM's language reference: `llvm.memcpy.p0.p0.i64` takes its size as i64.
  static const absl::NoDestructor<Type> kSize(
      Type{.kind = Type::Kind::kInteger, .bits = 64});
  static const absl::NoDestructor<Type> kBit(
      Type{.kind = Type::Kind::kInteger, .bits = 1});
  std::vector<Instruction> copies;
  for (size_t i = 0; i < function.parameters.size(); ++i) {
    Value &parameter = function.parameters[i];
    const Type *absl_nullable type = CopiedType(program, parameter);
    if (type == nullptr) continue;
    // One that has no name is not used, but has to be there all the same.
    // No name of a program begins with a space.
    if (parameter.name.empty()) parameter.name = absl::StrCat(" unnamed ", i);
    // LLVM's memcpy: to, from, the size, and whether it is volatile.
    Value to = {.kind = Value::Kind::kRegister,
                .type = parameter.type,
                .name = parameter.name};
    parameter.name = absl::StrCat(" given ", parameter.name);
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

// That `name` has it, if the program has `name`.
absl::Status HasParameter(const Module &program, const std::string &name,
                          size_t parameter) {
  auto found = program.functions.find(name);
  if (found == program.functions.end() ||
      parameter < found->second.parameters.size()) {
    return absl::OkStatus();
  }
  return InvalidArgumentErrorBuilder()
         << name << " has no parameter " << parameter;
}

// Whether a right may be of a value of `type`: of an address, or of a number
// that is no wider than one.
bool MayHaveRight(TypeRef type, std::span<const std::string> promises) {
  // The address of a copy is not what the program gives.
  if (absl::c_any_of(promises, [](std::string_view promise) {
        return promise.starts_with("byval");
      })) {
    return false;
  }
  constexpr int kMostBits = 64;  // source: an address of x86-64
  return type->kind == Type::Kind::kPointer ||
         (type->kind == Type::Kind::kInteger && type->bits <= kMostBits);
}

// `none` is what has no right of this kind.
absl::Status HasWhatHasTheRight(const Module &program, const std::string &name,
                                const RightLine &line,
                                const NoneOfRight &none) {
  auto found = program.functions.find(name);
  if (line.kind == RightLine::Kind::kTakesNone ||
      found == program.functions.end()) {
    return absl::OkStatus();
  }
  const Function &function = found->second;
  std::string what = absl::StrCat("what ", name, " returns");
  TypeRef type = Known(function.result);
  std::span<const std::string> promises;
  if (line.kind != RightLine::Kind::kMakesResult) {
    RETURN_IF_ERROR(HasParameter(program, name, line.parameter));
    const Value &parameter = function.parameters[line.parameter];
    what = absl::StrCat("parameter ", line.parameter, " of ", name);
    type = Known(parameter.type);
    promises = parameter.promises;
  }
  if (MayHaveRight(type, promises)) {
    if (none.bits == 0 || WidthOf(type) == none.bits) return absl::OkStatus();
    return InvalidArgumentErrorBuilder()
           << what << " is no i" << none.bits << ", as `none` of the right "
           << line.right << " is";
  }
  return InvalidArgumentErrorBuilder()
         << what << " is no address and no number of 64 bits or less, so it "
         << "can't have a right";
}

bool MakesIt(const RightLine &line) {
  return line.kind == RightLine::Kind::kMakes ||
         line.kind == RightLine::Kind::kMakesResult;
}

// Whether both say what becomes of one right. A parameter may have one before
// that is used, and another after that is made.
bool AreOfOne(const RightLine &line, const RightLine &other) {
  using Kind = RightLine::Kind;
  if (line.parameter != other.parameter) return false;
  if (line.kind == other.kind) return true;
  if (line.kind == Kind::kMakesResult || other.kind == Kind::kMakesResult) {
    return false;
  }
  return line.kind == Kind::kNeeds || line.kind == Kind::kPasses ||
         other.kind == Kind::kNeeds || other.kind == Kind::kPasses;
}

// Whether `line` can't be beside `other`, of the same function.
absl::Status AreBoth(const std::string &name, const RightLine &line,
                     const RightLine &other) {
  if (line.right != other.right) return absl::OkStatus();
  bool takes_none = line.kind == RightLine::Kind::kTakesNone;
  if (takes_none != (other.kind == RightLine::Kind::kTakesNone)) {
    return InvalidArgumentErrorBuilder()
           << name << " takes the right " << line.right
           << ", and a line says that it takes none";
  }
  if (line.kind != other.kind && MakesIt(line) && MakesIt(other)) {
    return InvalidArgumentErrorBuilder()
           << name << " makes the right " << line.right
           << " of what it returns and of a parameter, which may be one";
  }
  if (!AreOfOne(line, other)) return absl::OkStatus();
  return InvalidArgumentErrorBuilder()
         << "two lines say of the right " << line.right << " what " << name
         << " does";
}

// That the lines about rights speak of rights that there are, and of what is
// trusted, and that no two say another thing of one.
absl::Status CheckRights(const Spec &spec, const Module &program) {
  for (const auto &[name, lines] : spec.right_lines) {
    if (!spec.trusted.contains(name)) {
      return InvalidArgumentErrorBuilder() << name << " is not trusted";
    }
    for (size_t i = 0; i < lines.size(); ++i) {
      auto right = spec.rights.find(lines[i].right);
      if (right == spec.rights.end()) {
        return InvalidArgumentErrorBuilder()
               << "no line `right " << lines[i].right << "`";
      }
      RETURN_IF_ERROR(
          HasWhatHasTheRight(program, name, lines[i], right->second));
      for (const RightLine &other : std::span(lines).first(i)) {
        RETURN_IF_ERROR(AreBoth(name, lines[i], other));
      }
    }
  }
  return absl::OkStatus();
}

// What `line`, about `name`, has a proof take for granted: a pair and a
// sentence.
std::pair<std::string, std::string> TakenOfRight(const std::string &name,
                                                 const RightLine &line) {
  auto pair = [&](std::string_view kind) {
    return absl::StrCat(kind, " ", CxxName(name), " ", line.right);
  };
  if (line.kind == RightLine::Kind::kTakesNone) {
    return {pair("takes_none"),
            absl::StrCat(name, " takes no right ", line.right)};
  }
  if (line.kind == RightLine::Kind::kMakesResult) {
    return {pair("makes"), absl::StrCat("what ", name, " returns has a right ",
                                        line.right, " that nothing else has")};
  }
  if (line.kind == RightLine::Kind::kMakes) {
    return {pair("makes"),
            absl::StrCat("parameter ", line.parameter, " of ", name,
                         " has a right ", line.right, " after it")};
  }
  if (line.kind == RightLine::Kind::kNeeds) {
    return {pair("needs"), absl::StrCat(name, " leaves the right ", line.right,
                                        " of parameter ", line.parameter)};
  }
  if (line.kind == RightLine::Kind::kPasses) {
    return {pair("passes"),
            absl::StrCat(name, " takes the right ", line.right,
                         " of parameter ", line.parameter, ", but where ",
                         line.unless, " holds, and no other without a line")};
  }
  return {pair("uses"),
          absl::StrCat(name, " takes the right ", line.right, " of parameter ",
                       line.parameter, " and of no other without a line")};
}

void AddRights(const Spec &spec, Report &report) {
  for (const auto &[name, lines] : spec.right_lines) {
    for (const RightLine &line : lines) {
      auto [pair, assumption] = TakenOfRight(name, line);
      report.pairs.insert(std::move(pair));
      report.assumptions.push_back(std::move(assumption));
    }
  }
}

// Whether what is trusted is what a proof comes to. Of a cut (cut.h), which
// has checked that of all claims, this claim may come to some of it alone.
absl::Status AreCalled(const Spec &spec, const Module &program, bool of_a_cut) {
  for (const auto &[name, predicates] : spec.trusted) {
    if (!of_a_cut && !program.functions.contains(name) &&
        !spec.never.contains(name)) {
      return InvalidArgumentErrorBuilder()
             << "no proof comes to " << name << ", which is trusted";
    }
  }
  std::vector<std::string> promising(spec.keeps_none.begin(),
                                     spec.keeps_none.end());
  for (const auto &[name, parameters] : spec.changes_only) {
    promising.push_back(name);
  }
  for (const std::string &name : promising) {
    if (spec.trusted.contains(name)) continue;
    return InvalidArgumentErrorBuilder() << name << " is not trusted";
  }
  for (const auto &[name, parameters] : spec.changes_only) {
    if (parameters.empty()) continue;
    RETURN_IF_ERROR(HasParameter(program, name, parameters.rbegin()->first));
  }
  return CheckRights(spec, program);
}

// Whether the type of a parameter says how large the object is that it is the
// address of, or what the address is a multiple of.
bool TellsOfObjects(const Function &function) {
  return absl::c_any_of(function.parameters, [](const Value &parameter) {
    return absl::c_any_of(parameter.promises, [](std::string_view promise) {
      return promise.starts_with("dereferenceable(") ||
             promise.starts_with("align ");
    });
  });
}

// What whoever calls a claim owes: no caller is proven to keep it yet.
void AddOwed(const Spec &spec, const Module &program,
             absl::optional_ref<const std::string> only, Report &report) {
  for (const std::string &claim : spec.proved) {
    if (only.has_value() && claim != *only) continue;
    // Compare() has proven it, so it is there.
    if (TellsOfObjects(program.functions.find(claim)->second)) {
      report.pairs.insert(absl::StrCat("given ", CxxName(claim)));
    }
    auto found = spec.required.find(claim);
    if (found == spec.required.end()) continue;
    for (const std::string &predicate : found->second) {
      report.pairs.insert(
          absl::StrCat("requires ", CxxName(claim), " ", CxxName(predicate)));
    }
  }
}

// A parameter of `changes_only`, as the line has it.
void AppendChanged(std::string *absl_nonnull text,
                   const std::pair<const size_t, std::optional<uint64_t>> &of) {
  absl::StrAppend(text, of.first);
  if (of.second.has_value()) absl::StrAppend(text, ":", *of.second);
}

void AddAssumptions(const Spec &spec, Report &report) {
  for (const auto &[name, predicates] : spec.trusted) {
    if (spec.never.contains(name)) continue;
    report.pairs.insert(absl::StrCat("trusted ", CxxName(name)));
    report.assumptions.push_back(absl::StrCat(
        name, " returns",
        predicates.empty()
            ? ", and anything may be so then"
            : absl::StrCat(" where ", absl::StrJoin(predicates, " and "),
                           " holds")));
  }
  for (const std::string &name : spec.keeps_none) {
    report.pairs.insert(absl::StrCat("keeps_none ", CxxName(name)));
    report.assumptions.push_back(absl::StrCat(
        name, " leaves no address that it is given in the memory"));
  }
  for (const auto &[name, parameters] : spec.changes_only) {
    report.pairs.insert(absl::StrCat("changes_only ", CxxName(name)));
    report.assumptions.push_back(
        parameters.empty()
            ? absl::StrCat(name, " changes no memory")
            : absl::StrCat(name, " changes only what is at its parameters ",
                           absl::StrJoin(parameters, ", ", AppendChanged)));
  }
  AddRights(spec, report);
  for (const Field &field : spec.fields) {
    if (!field.range.has_value() && !field.extent.has_value()) continue;
    report.pairs.insert(
        absl::StrCat("field ", field.type, " member ", field.member));
    report.assumptions.push_back(
        absl::StrCat("Member ", field.member, " of ", field.type,
                     " keeps to its limits in the memory that is given"));
  }
}

}  // namespace

absl::StatusOr<Report> Prove(std::string_view program, Spec spec,
                             Solver &solver, const CompareOptions &options) {
  for (const std::string &name : spec.never) {
    if (absl::StrContains(program, absl::StrCat("@", name, "("))) continue;
    return InvalidArgumentErrorBuilder() << "no function " << name;
  }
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
  RETURN_IF_ERROR(AreCalled(spec, real, options.of_a_cut));
  RETURN_IF_ERROR(FollowAll(real, spec));
  ASSIGN_OR_RETURN(Report report, Compare(real, proved, spec, solver, options));
  AddOwed(spec, real, options.only, report);
  AddAssumptions(spec, report);
  return report;
}

}  // namespace bedrock
