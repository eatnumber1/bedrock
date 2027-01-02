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
#include "bedrock/equivalence/crux_proofs.h"
#include "bedrock/equivalence/ir.h"
#include "bedrock/equivalence/solver.h"
#include "bedrock/equivalence/spec.h"
#include "bedrock/equivalence/stand_ins.h"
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

// Whether what `spec` has to be followed from the entry is so: no way begins
// where a loop does.
absl::Status BeginsAtEntry(const Spec &spec) {
  if (spec.from_entry.empty()) return absl::OkStatus();
  for (const std::string &name : spec.from_entry) {
    if (absl::c_linear_search(spec.proved, name)) continue;
    return InvalidArgumentErrorBuilder()
           << "`from_entry " << name << "` without a line `true " << name
           << "`";
  }
  if (spec.from_entry.size() == spec.proved.size() && spec.held.empty() &&
      spec.following.empty() && spec.ending.empty()) {
    return absl::OkStatus();
  }
  return InvalidArgumentErrorBuilder()
         << "`from_entry` is of each claim of a specification, and with no "
            "line of what is so at a loop";
}

// Has `spec` say that a proof follows into all but what is proved, and stops at
// loops, or nowhere if it is `from_entry`.
absl::Status FollowAll(const Module &program, Spec &spec) {
  for (const auto &[name, function] : program.functions) {
    if (function.blocks.empty()) continue;
    RETURN_IF_ERROR(Follow(name, spec));
    absl::btree_set<size_t> loops = LoopsOf(function);
    for (size_t i = 0; i < function.blocks.size(); ++i) {
      std::pair at(name, function.blocks[i].name);
      bool is_place = loops.contains(i) || spec.held.contains(at);
      if (!is_place || !spec.from_entry.empty()) spec.apart.insert(at);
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
    auto copied = absl::c_find_if(
        parameter.promises,
        [](std::string_view said) { return said.starts_with("byval"); });
    parameter.copied = *copied;
    parameter.promises.erase(copied);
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

// Whether each stand-in is there, as what a proof comes to is.
absl::Status AreStandInsCalled(const Spec &spec, const Module &program) {
  for (const auto &[name, function] : spec.stand_ins) {
    auto found = program.functions.find(name);
    if (found != program.functions.end() && !found->second.blocks.empty()) {
      continue;
    }
    return InvalidArgumentErrorBuilder()
           << "no proof comes to the stand-in " << name;
  }
  return absl::OkStatus();
}

absl::Status IsAssemblyThere(const Spec &spec, const Module &program) {
  for (const std::string &name : AssemblyOf(spec)) {
    if (program.functions.contains(name)) continue;
    return InvalidArgumentErrorBuilder() << "no function " << name;
  }
  return absl::OkStatus();
}

// Whether `parameters` are some of `function`, and `are_addresses`.
absl::Status AreParameters(const std::string &name, const Function &function,
                           const Parameters &parameters, bool are_addresses) {
  for (const auto &[parameter, bytes] : parameters) {
    if (parameter >= function.parameters.size()) {
      return InvalidArgumentErrorBuilder()
             << name << " has no parameter " << parameter;
    }
    if (are_addresses && Known(function.parameters[parameter].type)->kind !=
                             Type::Kind::kPointer) {
      return InvalidArgumentErrorBuilder()
             << "parameter " << parameter << " of " << name << " is no address";
    }
  }
  return absl::OkStatus();
}

// The same of what `changes_only` and `keeps_only` name. What is kept may be in
// a number.
absl::Status AreOfParameters(const Spec &spec, const Module &program) {
  for (const auto *only : {&spec.changes_only, &spec.keeps_only}) {
    for (const auto &[name, parameters] : *only) {
      auto found = program.functions.find(name);
      if (found == program.functions.end()) continue;
      RETURN_IF_ERROR(AreParameters(name, found->second, parameters,
                                    only == &spec.changes_only));
    }
  }
  return absl::OkStatus();
}

absl::Status HasParameter(const std::string &name, const Function &function,
                          size_t parameter) {
  if (parameter < function.parameters.size()) return absl::OkStatus();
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
    RETURN_IF_ERROR(HasParameter(name, function, line.parameter));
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
    bool is_trusted = spec.trusted.contains(name);
    bool stands_in = spec.stand_ins.contains(name);
    for (size_t i = 0; i < lines.size(); ++i) {
      // What a stand-in takes, it takes by a call.
      if (!is_trusted &&
          (!stands_in || lines[i].kind != RightLine::Kind::kTakesNone)) {
        return InvalidArgumentErrorBuilder() << name << " is not trusted";
      }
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

// Adds to `open` what `function` calls by its name, if that is not in `seen`.
void AddCalled(const Function &function, absl::btree_set<std::string> &seen,
               std::vector<std::string> &open) {
  for (const Block &block : function.blocks) {
    for (const Instruction &each : block.instructions) {
      bool is_named =
          each.code == Code::kCall && each.callee.kind == Value::Kind::kGlobal;
      if (is_named && seen.insert(each.callee.name).second) {
        open.push_back(each.callee.name);
      }
    }
  }
}

// The rights that `stand_in` speaks of: it comes to a call of what has a line
// that says more of one than that it is not taken.
absl::btree_set<std::string> SpokenOfBy(const Spec &spec, const Module &program,
                                        const std::string &stand_in) {
  absl::btree_set<std::string> rights;
  absl::btree_set<std::string> seen = {stand_in};
  std::vector<std::string> open = {stand_in};
  while (!open.empty()) {
    std::string name = std::move(open.back());
    open.pop_back();
    auto lines = spec.right_lines.find(name);
    if (lines != spec.right_lines.end()) {
      for (const RightLine &line : lines->second) {
        if (line.kind != RightLine::Kind::kTakesNone) rights.insert(line.right);
      }
    }
    // What is trusted has no body here.
    auto found = program.functions.find(name);
    if (found != program.functions.end()) AddCalled(found->second, seen, open);
  }
  return rights;
}

// Finds what each stand-in is silent on.
void FindSilence(const Module &program, Spec &spec) {
  for (const auto &[name, function] : spec.stand_ins) {
    absl::btree_set<std::string> said = SpokenOfBy(spec, program, name);
    auto lines = spec.right_lines.find(name);
    if (lines != spec.right_lines.end()) {
      for (const RightLine &line : lines->second) said.insert(line.right);
    }
    absl::btree_set<std::string> &silent_on = spec.silent_on[name];
    for (const auto &[right, none] : spec.rights) {
      if (!said.contains(right)) silent_on.insert(right);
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
  RETURN_IF_ERROR(AreStandInsCalled(spec, program));
  std::vector<std::string> promising(spec.frees_none.begin(),
                                     spec.frees_none.end());
  for (const auto *only : {&spec.keeps_only, &spec.changes_only}) {
    for (const auto &[name, parameters] : *only) promising.push_back(name);
  }
  promising.insert(promising.end(), spec.sets.begin(), spec.sets.end());
  for (const std::string &name : promising) {
    if (spec.trusted.contains(name)) continue;
    return InvalidArgumentErrorBuilder() << name << " is not trusted";
  }
  RETURN_IF_ERROR(AreOfParameters(spec, program));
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
      report.Assume(
          absl::StrCat("given ", CxxName(claim)),
          absl::StrCat("what calls ", claim,
                       " gives it what the types of its parameters say"));
    }
  }
}

// What a proof over stand-ins takes for granted of them.
void AddStandIns(const Spec &spec, Report &report) {
  for (const auto &[name, function] : spec.stand_ins) {
    if (!function.empty()) {
      report.Assume(
          absl::StrCat("rests_on ", CxxName(function)),
          absl::StrCat("what the proof of the guarantee of ", function,
                       " takes for granted, and that it returns"));
      continue;
    }
    report.Assume(
        absl::StrCat("stand_in ", CxxName(name)),
        absl::StrCat(
            "what ", name,
            " stands in for returns, and does nothing that it could not do"));
  }
}

// The same of the C that is called in place of `assembly`, by its NAME.
void AddAssembly(const absl::btree_set<std::string> &assembly,
                 const CruxProofs &proofs, Report &report) {
  for (const std::string &name : assembly) {
    std::string what = absl::StrCat("assembly ", name);
    absl::btree_set<std::string> rest = RestsOn(proofs, what);
    for (const std::string &pair : rest) {
      report.Assume(
          pair,
          pair == what
              ? absl::StrCat(kStandInOf, name, " does what the text of ",
                             kAssemblyOf, name,
                             " does, and that is one step for other threads if "
                             "it has `lock`")
              : absl::StrCat(kStandInOf, name,
                             " is proven to do what its text does, over ",
                             absl::StrJoin(rest, ", ")));
    }
  }
}

// A parameter of `changes_only` or `keeps_only`, as the line has it.
void AppendNamed(std::string *absl_nonnull text,
                 const std::pair<const size_t, std::optional<uint64_t>> &of) {
  absl::StrAppend(text, of.first);
  if (of.second.has_value()) absl::StrAppend(text, ":", *of.second);
}

// Whether the function is an `operator new` or `operator new[]`.
bool IsNew(std::string_view name) {
  return name.starts_with("_Znw") || name.starts_with("_Zna");
}

// What is said of a function, and not proven: that is `owed` if it has such a
// line, and `assumed` if not.
void AddSaid(const Spec &spec, std::string_view kind, const std::string &name,
             std::string_view what, Report &report,
             std::string_view right = "") {
  bool is_owed = spec.owed.contains(name);
  std::string owed = kind == "trusted" ? "owed" : absl::StrCat("owed ", kind);
  report.Assume(absl::StrCat(is_owed ? owed : kind, " ", CxxName(name),
                             right.empty() ? "" : " ", right),
                absl::StrCat(name, what));
}

// The same of what `line` says of `name`, and which right it is of.
void AddRight(const Spec &spec, const std::string &name, const RightLine &line,
              Report &report) {
  switch (line.kind) {
    case RightLine::Kind::kTakesNone:
      AddSaid(spec, "takes_none", name,
              absl::StrCat(" takes no right ", line.right), report, line.right);
      return;
    case RightLine::Kind::kMakesResult:
      AddSaid(spec, "makes", name,
              absl::StrCat(" returns what has a right ", line.right,
                           " that nothing else has"),
              report, line.right);
      return;
    case RightLine::Kind::kMakes:
      AddSaid(spec, "makes", name,
              absl::StrCat(" gives its parameter ", line.parameter, " a right ",
                           line.right),
              report, line.right);
      return;
    case RightLine::Kind::kUses:
      AddSaid(spec, "uses", name,
              absl::StrCat(" takes the right ", line.right, " of parameter ",
                           line.parameter, " and of no other without a line"),
              report, line.right);
      return;
    case RightLine::Kind::kNeeds:
      AddSaid(spec, "needs", name,
              absl::StrCat(" leaves the right ", line.right, " of parameter ",
                           line.parameter),
              report, line.right);
      return;
    case RightLine::Kind::kPasses:
      AddSaid(spec, "passes", name,
              absl::StrCat(" takes the right ", line.right, " of parameter ",
                           line.parameter, ", but where ", line.unless,
                           " holds, and no other without a line"),
              report, line.right);
      return;
  }
}

// What a stand-in for `function` says of rights, which its guarantee can't say
// yet: so no proof has shown it.
void AddRightsOfProven(const Spec &spec, const std::string &stand_in,
                       const std::string &function, Report &report) {
  const absl::btree_set<std::string> &silent_on = spec.silent_on.at(stand_in);
  auto lines = spec.right_lines.find(stand_in);
  for (const auto &[right, none] : spec.rights) {
    if (silent_on.contains(right)) continue;
    bool takes_none = lines != spec.right_lines.end() &&
                      absl::c_any_of(lines->second, [&](const RightLine &line) {
                        return line.right == right;
                      });
    AddSaid(spec, takes_none ? "takes_none" : "rights", function,
            takes_none ? absl::StrCat(" takes no right ", right, ", as ",
                                      stand_in, " says")
                       : absl::StrCat(" does to each right ", right, " what ",
                                      stand_in, " does"),
            report, right);
  }
}

void AddRights(const Spec &spec, Report &report) {
  for (const auto &[name, function] : spec.stand_ins) {
    if (!function.empty()) AddRightsOfProven(spec, name, function, report);
  }
  for (const auto &[name, lines] : spec.right_lines) {
    // It is said of what it stands in for, above.
    auto stands_in = spec.stand_ins.find(name);
    if (stands_in != spec.stand_ins.end() && !stands_in->second.empty()) {
      continue;
    }
    for (const RightLine &line : lines) {
      AddRight(spec, name, line, report);
    }
  }
}

// That what gives memory gives as much as it says.
void AddSizes(const Spec &spec, Report &report) {
  absl::btree_set<std::string> sized;
  for (const FunctionReport &function : report.functions) {
    sized.insert(function.sized.begin(), function.sized.end());
  }
  for (const std::string &name : sized) {
    AddSaid(spec, "allocsize", name,
            " gives null, or an object of the size that it is declared to give",
            report);
  }
}

void AddFreesNone(const Spec &spec, Report &report) {
  for (const std::string &name : spec.frees_none) {
    AddSaid(spec, "frees_none", name, " ends no object", report);
    if (!IsNew(name)) continue;
    AddSaid(spec, "new_handler", name,
            " calls no handler that may end one: no program that links this "
            "sets a handler of `new`",
            report);
  }
}

// What is said of what a call changes and keeps.
void AddOnly(const Spec &spec, Report &report) {
  for (const auto &[name, parameters] : spec.keeps_only) {
    AddSaid(spec, parameters.empty() ? "keeps_none" : "keeps_only", name,
            absl::StrCat(" leaves no address that it is given in the memory",
                         parameters.empty() ? "" : " but its parameters ",
                         absl::StrJoin(parameters, ", ", AppendNamed)),
            report);
  }
  for (const auto &[name, parameters] : spec.changes_only) {
    AddSaid(spec, parameters.empty() ? "changes_nothing" : "changes_only", name,
            parameters.empty()
                ? " changes no memory"
                : absl::StrCat(" changes only what is at its parameters ",
                               absl::StrJoin(parameters, ", ", AppendNamed)),
            report);
  }
}

void AddAssumptions(const Spec &spec, Report &report) {
  for (const auto &[name, predicates] : spec.trusted) {
    if (spec.never.contains(name)) continue;
    AddSaid(spec, "trusted", name,
            predicates.empty()
                ? " returns, and anything may be so then"
                : absl::StrCat(" returns where ",
                               absl::StrJoin(predicates, " and "), " holds"),
            report);
  }
  AddOnly(spec, report);
  for (const std::string &name : spec.sets) {
    AddSaid(spec, "sets", name,
            " leaves no byte unset that it may set, also where it fails",
            report);
  }
  AddRights(spec, report);
  AddFreesNone(spec, report);
  AddSizes(spec, report);
  AddStandIns(spec, report);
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
  RETURN_IF_ERROR(IsAssemblyThere(spec, real));
  RETURN_IF_ERROR(UseStandIns(real));
  // Both have the same C in its place, and the report has each.
  absl::btree_set<std::string> assembly = std::exchange(real.stand_ins, {});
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
  RETURN_IF_ERROR(BeginsAtEntry(spec));
  FindSilence(real, spec);
  RETURN_IF_ERROR(FollowAll(real, spec));
  ASSIGN_OR_RETURN(Report report, Compare(real, proved, spec, solver, options));
  AddOwed(spec, real, options.only, report);
  AddAssumptions(spec, report);
  AddAssembly(assembly, program.crux_proofs, report);
  return report;
}

}  // namespace bedrock
