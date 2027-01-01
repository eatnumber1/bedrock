// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/shared_state/judge.h"

#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "bedrock/status.h"
#include "tools/shared_state/facts.h"
#include "tools/shared_state/index.h"
#include "tools/shared_state/while_serving.h"

namespace bedrock {
namespace {

// What protects an object that the walk came to.
enum class Protection { kNone, kConst, kGuarded };

// That of a field or a variable, in an object with that of `outer`.
Protection ProtectionOf(const Declaration &declared, Protection outer) {
  if (declared.guard == "guarded") return Protection::kGuarded;
  bool constant =
      declared.storage == "const" || declared.storage == "constexpr";
  if (constant && outer == Protection::kNone) return Protection::kConst;
  if (declared.storage == "mutable" && outer == Protection::kConst) {
    return Protection::kNone;
  }
  return outer;
}

class SharedWalk {
 public:
  SharedWalk(const ProgramIndex &index, const WhileServing &while_serving)
      : index_(index), while_serving_(while_serving) {}

  // An object of the type `record`, in or behind what is called `from`. What
  // is wrong with the type is so for each that comes to it, not for the first.
  void Visit(const std::string &record, Protection protection,
             const std::string &from) {
    if (!index_.records.contains(record)) {
      Report(from, "opaque",
             absl::StrCat("no file of the program defines ", record));
    }
    if (index_.unions.contains(record)) {
      Report(from, "union",
             absl::StrCat("the fields of ", record, " share their bytes"));
    }
    if (seen_.insert({record, protection}).second) {
      waiting_.push_back({.record = record, .protection = protection});
    }
  }

  void Look(const Declaration &declared, Protection outer) {
    LookAtGuards(declared);
    if (declared.storage == "thread_local") {
      Report(declared.name, "thread_local",
             "a thread serves one request after the other");
    }
    Protection protection = ProtectionOf(declared, outer);
    bool has_value = declared.what == "value" || declared.what == "atomic";
    if (protection != Protection::kConst && has_value) {
      LookAtWriters(declared, protection);
    }
    for (const TypePart &part : declared.parts) {
      Follow(declared, part, protection);
    }
  }

  void Report(const std::string &name, std::string_view kind,
              std::string_view why) {
    found_.try_emplace({name, std::string(kind)}, why);
  }

  std::vector<SharedFinding> Findings() && {
    while (!waiting_.empty()) {
      Reached reached = std::move(waiting_.back());
      waiting_.pop_back();
      LookInside(reached);
    }
    std::vector<SharedFinding> findings;
    findings.reserve(found_.size());
    for (const auto &[row, why] : found_) {
      SharedFinding finding = {
          .name = row.first, .kind = row.second, .why = why};
      auto layouts = index_.layouts.find(row.first);
      if (layouts != index_.layouts.end()) finding.layouts = layouts->second;
      findings.push_back(std::move(finding));
    }
    return findings;
  }

 private:
  struct Reached {
    std::string record;
    Protection protection = Protection::kNone;
  };

  void LookAtGuards(const Declaration &declared) {
    if (declared.guard == "misguarded" ||
        declared.pointee_guard == "misguarded") {
      Report(declared.name, "guard",
             "guarded by what is no lock that is known");
    }
    if (declared.guard != "guarded") return;
    for (const std::string &function :
         NamesOf(index_.unchecked, declared.name)) {
      Report(declared.name, "unchecked",
             absl::StrCat("used in ", index_.Readable(function),
                          ", where Clang checks no lock"));
    }
  }

  void LookAtWriters(const Declaration &declared, Protection protection) {
    std::vector<std::string> writers;
    std::string first;
    for (const std::string &function : NamesOf(index_.writers, declared.name)) {
      auto serves = while_serving_.find(function);
      if (serves == while_serving_.end()) continue;
      if (first.empty()) first = serves->second;
      writers.push_back(index_.Readable(function));
    }
    if (writers.empty()) return;
    std::string_view kind = declared.what == "atomic" ? "atomic" : "written";
    if (protection == Protection::kGuarded) kind = "guarded";
    Report(declared.name, kind,
           absl::StrCat(declared.place, ": written by ",
                        absl::StrJoin(writers, ", "), "; the first runs since ",
                        first));
  }

  void Follow(const Declaration &declared, const TypePart &part,
              Protection protection) {
    bool guards_pointee = declared.pointee_guard == "guarded";
    if (part.how == "value") {
      Visit(part.what, protection, declared.name);
    } else if (part.how == "pointee") {
      VisitPointee(declared.name, part.what,
                   guards_pointee ? Protection::kGuarded : Protection::kNone);
    } else if (part.what != "pointer") {
      Report(declared.name, part.what,
             absl::StrCat(declared.place, ": not followed"));
    } else if (declared.storage != "constexpr") {
      // What a constexpr points to is a literal, or a variable with facts of
      // its own.
      Report(declared.name, guards_pointee ? "guarded" : part.what,
             absl::StrCat(declared.place, ": what it points to has no name"));
    }
  }

  // It may be an object of any class derived from `record`.
  void VisitPointee(const std::string &from, const std::string &record,
                    Protection protection) {
    std::vector<std::string> classes = {record};
    NameSet seen;
    while (!classes.empty()) {
      std::string next = std::move(classes.back());
      classes.pop_back();
      if (!seen.insert(next).second) continue;
      Visit(next, protection, from);
      absl::c_copy(NamesOf(index_.derived, next), std::back_inserter(classes));
    }
  }

  void LookInside(const Reached &reached) {
    for (const std::string &base : NamesOf(index_.bases, reached.record)) {
      Visit(base, reached.protection, reached.record);
    }
    auto fields = index_.fields.find(reached.record);
    if (fields == index_.fields.end()) return;
    for (const Declaration &field : fields->second) {
      Look(field, reached.protection);
    }
  }

  const ProgramIndex &index_;
  const WhileServing &while_serving_;
  absl::btree_set<std::pair<std::string, Protection>> seen_;
  std::vector<Reached> waiting_;
  absl::btree_map<std::pair<std::string, std::string>, std::string> found_;
};

}  // namespace

absl::StatusOr<std::vector<SharedFinding>> Judge(
    const FactLines &facts, const ServingProgram &program) {
  ASSIGN_OR_RETURN(ProgramIndex index, IndexOf(facts));
  ASSIGN_OR_RETURN(WhileServing while_serving,
                   FunctionsWhileServing(index, program.serving));
  for (const std::string &lock : program.locks) {
    bool guards = absl::c_any_of(index.guards, [&lock](const auto &guarded) {
      return guarded.second.contains(lock);
    });
    if (!guards) {
      return FailedPreconditionErrorBuilder()
             << "no GUARDED_BY of the program needs " << lock
             << " to be listed as a lock";
    }
  }
  index.Trust(program.locks);
  SharedWalk walk(index, while_serving);
  if (program.roots.empty()) {
    return InvalidArgumentErrorBuilder() << "no root type is given";
  }
  for (const std::string &root : program.roots) {
    if (!index.records.contains(root)) {
      return NotFoundErrorBuilder()
             << "no file of the program defines the root type " << root;
    }
    walk.Visit(root, Protection::kNone, root);
  }
  for (const Declaration &variable : index.variables) {
    walk.Look(variable, Protection::kNone);
  }
  for (const auto &[function, types] : index.casts) {
    // One that a file defines and nothing uses, as headers have many. Main has
    // a user of its own, and so has what the facts give no function's name.
    bool unused = index.functions.contains(function) && function != "main" &&
                  NamesOf(index.callers, function).empty() &&
                  !index.named_by.contains(function) &&
                  !index.any_time.contains(function);
    if (unused) continue;
    walk.Report(index.Readable(function), "cast",
                absl::StrCat("it takes the const from a ", *types.begin(),
                             " that others may see"));
  }
  return std::move(walk).Findings();
}

}  // namespace bedrock
