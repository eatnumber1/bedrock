// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/bounded/bounded_work.h"

#include <algorithm>
#include <cstddef>
#include <deque>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/nullability.h"
#include "absl/container/btree_map.h"
#include "absl/container/flat_hash_map.h"
#include "absl/container/flat_hash_set.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/status.h"
#include "tools/blocking/blocking_calls.h"

namespace dcfs {
namespace {

// What stands for the destruction of all that a function has made
// (AddDestructions).
constexpr std::string_view kEnds = ".ends";

// The place of a destruction.
constexpr std::string_view kPlace = "(its end)";

// What the linker adds to the second of two equal names.
std::string_view WithoutNumber(std::string_view symbol) {
  // Nothing, if it has only digits.
  std::string_view name =
      symbol.substr(0, symbol.find_last_not_of("0123456789") + 1);
  return name.size() < symbol.size() && absl::ConsumeSuffix(&name, ".")
             ? name
             : symbol;
}

// A part of a coroutine that LLVM has split: `COROUTINE.resume`, or
// `COROUTINE.resume.3`.
struct Part {
  std::string_view coroutine;
  std::string_view kind;
};
std::optional<Part> PartOf(std::string_view symbol) {
  std::string_view name = WithoutNumber(symbol);
  for (std::string_view kind : {".resume", ".destroy", ".cleanup"}) {
    if (absl::ConsumeSuffix(&name, kind)) {
      return Part{.coroutine = name, .kind = kind};
    }
  }
  return std::nullopt;
}

// The numbers of the parts differ, so another coroutine of the name is told
// from this one by its file.
using Coroutine = std::pair<std::string, std::string>;
Coroutine CoroutineOf(std::string_view symbol, const Work &work) {
  std::optional<Part> part = PartOf(symbol);
  return {work.file, std::string(part.has_value() ? part->coroutine
                                                  : WithoutNumber(symbol))};
}

std::string NameOf(std::string_view symbol) {
  absl::ConsumeSuffix(&symbol, kEnds);
  if (std::optional<Part> part = PartOf(symbol)) symbol = part->coroutine;
  return PlainName(WithoutNumber(symbol));
}

// A coroutine that is destroyed destroys what it has made and not ended, and so
// on, all in one step. No call shows it, since only the frame says what it
// destroys. So who makes a coroutine calls its destruction here, and `F.ends`
// destroys what F makes, itself or further down.
void AddDestructions(WorkOfProgram &program) {
  absl::flat_hash_map<Coroutine, std::string> resumes;
  WorkOfProgram ends;
  for (auto &[symbol, work] : program) {
    if (std::optional<Part> part = PartOf(symbol);
        part.has_value() && part->kind == ".resume") {
      resumes[CoroutineOf(symbol, work)] = symbol;
    }
    Work &all = ends[absl::StrCat(symbol, kEnds)];
    all.calls = work.makes;
    for (const Work::Call &call : work.calls) {
      Work::Call ended = {
          .times = call.times, .place = call.place, .callees = {}};
      for (const std::string &callee : call.callees) {
        if (program.contains(callee)) {
          ended.callees.push_back(absl::StrCat(callee, kEnds));
        }
      }
      if (!ended.callees.empty()) all.calls.push_back(std::move(ended));
    }
    absl::c_copy(work.makes, std::back_inserter(work.calls));
  }
  for (auto &[symbol, work] : program) {
    std::optional<Part> part = PartOf(symbol);
    if (!part.has_value() || part->kind == ".resume") continue;
    auto resume = resumes.find(CoroutineOf(symbol, work));
    if (resume == resumes.end()) continue;
    work.calls.push_back({.times = 1,
                          .place = std::string(kPlace),
                          .callees = {absl::StrCat(resume->second, kEnds)}});
  }
  program.merge(ends);
}

class Finder {
 public:
  Finder(const WorkOfProgram &program, const KnownCalls &known,
         double most_steps)
      : program_(program), known_(known), most_steps_(most_steps) {}

  BoundedReport Find() &&;

 private:
  // How a function was reached first.
  struct Reached {
    const std::string *absl_nullable by;
    const std::string *absl_nullable place;
  };
  using Ways = absl::flat_hash_map<std::string_view, Reached>;

  bool IsKnown(const std::string &symbol);
  double StepsOf(const std::string &symbol);
  void Follow(const std::string &name, const std::vector<std::string> &parts);
  void Add(const std::string &coroutine, std::string cause,
           std::vector<std::string> path);

  const WorkOfProgram &program_;
  const KnownCalls &known_;
  double most_steps_;
  absl::flat_hash_map<std::string, bool> is_known_;
  absl::flat_hash_map<std::string, double> steps_;
  // Those whose steps are being counted, and those met again meanwhile.
  absl::flat_hash_set<std::string> counting_;
  absl::flat_hash_set<std::string> recursive_;
  absl::btree_map<std::string, Unbounded> causes_;
  BoundedReport report_;
};

bool Finder::IsKnown(const std::string &symbol) {
  auto [known, is_new] = is_known_.try_emplace(symbol, false);
  if (is_new) {
    Waiting waiting = known_.Find(NameOf(symbol));
    known->second = waiting == Waiting::kNever || waiting == Waiting::kAccepted;
  }
  return known->second;
}

double Finder::StepsOf(const std::string &symbol) {
  auto function = program_.find(symbol);
  if (function == program_.end() || IsKnown(symbol)) return 1;
  if (auto counted = steps_.find(symbol); counted != steps_.end()) {
    return counted->second;
  }
  if (!counting_.insert(symbol).second) {
    recursive_.insert(symbol);
    return 0;
  }
  double steps = function->second.steps;
  for (const Work::Call &call : function->second.calls) {
    double most = 0;
    for (const std::string &callee : call.callees) {
      most = std::max(most, StepsOf(callee));
    }
    steps += call.times * most;
  }
  counting_.erase(symbol);
  steps_[symbol] = steps;
  return steps;
}

void Finder::Add(const std::string &coroutine, std::string cause,
                 std::vector<std::string> path) {
  auto [known, is_new] = causes_.try_emplace(cause);
  if (!is_new) {
    ++known->second.others;
    return;
  }
  known->second = {.coroutine = coroutine,
                   .cause = std::move(cause),
                   .path = std::move(path)};
}

// `parts` are those of the coroutines called `name`.
void Finder::Follow(const std::string &name,
                    const std::vector<std::string> &parts) {
  Ways ways;
  std::deque<const std::string *> left;
  double steps = 0;
  for (const std::string &part : parts) {
    steps = std::max(steps, StepsOf(part));
    ways.try_emplace(part, Reached{.by = nullptr, .place = nullptr});
    left.push_back(&part);
  }
  report_.steps[name] = steps;
  if (steps > most_steps_) {
    report_.unbounded.push_back(
        {.coroutine = name,
         .cause = "too many steps",
         .path = {absl::StrFormat("%.0f, and %.0f are the most", steps,
                                  most_steps_)}});
  }
  absl::flat_hash_set<std::string> seen;
  auto add = [&](std::string cause, std::string_view symbol,
                 std::string_view last) {
    if (!seen.insert(cause).second) return;
    std::deque<std::string> path;
    if (!last.empty()) path.emplace_back(last);
    for (Reached way = ways.at(symbol); way.by != nullptr;
         way = ways.at(symbol)) {
      path.push_front(absl::StrCat(*way.place, ": ", NameOf(symbol)));
      symbol = *way.by;
    }
    Add(name, std::move(cause), {path.begin(), path.end()});
  };
  while (!left.empty()) {
    const std::string &symbol = *left.front();
    left.pop_front();
    auto function = program_.find(symbol);
    if (function == program_.end()) {
      add(absl::StrCat(NameOf(symbol), " (not in a list of known calls)"),
          symbol, "");
      continue;
    }
    if (recursive_.contains(symbol)) {
      add(absl::StrCat("recursion in ", NameOf(symbol)), symbol, "");
    }
    for (const Work::Problem &problem : function->second.problems) {
      add(absl::StrCat(problem.kind, " in ", NameOf(symbol)), symbol,
          problem.place);
    }
    for (const Work::Call &call : function->second.calls) {
      for (const std::string &callee : call.callees) {
        if (IsKnown(callee)) continue;
        Reached way = {.by = &symbol, .place = &call.place};
        if (ways.try_emplace(callee, way).second) left.push_back(&callee);
      }
    }
  }
}

BoundedReport Finder::Find() && {
  absl::btree_map<std::string, std::vector<std::string>> coroutines;
  absl::flat_hash_map<Coroutine, std::string> names;
  for (const auto &[symbol, work] : program_) {
    std::optional<Part> part = PartOf(symbol);
    if (!part.has_value()) continue;
    std::string name = PlainName(part->coroutine);
    coroutines[name].push_back(symbol);
    names[CoroutineOf(symbol, work)] = name;
  }
  // What it does before its first wait.
  for (const auto &[symbol, work] : program_) {
    if (PartOf(symbol).has_value()) continue;
    auto name = names.find(CoroutineOf(symbol, work));
    if (name != names.end()) coroutines[name->second].push_back(symbol);
  }
  for (const auto &[name, parts] : coroutines) Follow(name, parts);
  for (auto &[cause, unbounded] : causes_) {
    report_.unbounded.push_back(std::move(unbounded));
  }
  return std::move(report_);
}

}  // namespace

absl::StatusOr<WorkOfProgram> ReadWork(std::string_view lines) {
  WorkOfProgram program;
  Work *absl_nullable work = nullptr;
  for (std::string_view line : absl::StrSplit(lines, '\n', absl::SkipEmpty())) {
    std::vector<std::string> fields = absl::StrSplit(line, '\t');
    double number = 0;
    if (fields.size() == 3 && fields[0] == "function" &&
        absl::SimpleAtod(fields[2], &number)) {
      work = &program[fields[1]];
      work->steps = number;
    } else if (fields.size() == 2 && fields[0] == "file" && work != nullptr) {
      work->file = fields[1];
    } else if (fields.size() == 3 && fields[0] == "makes" && work != nullptr &&
               absl::SimpleAtod(fields[1], &number)) {
      work->makes.push_back({.times = number,
                             .place = std::string(kPlace),
                             .callees = {fields[2]}});
    } else if (fields.size() == 3 && fields[0] == "problem" &&
               work != nullptr) {
      work->problems.push_back({.kind = fields[1], .place = fields[2]});
    } else if (fields.size() > 3 && fields[0] == "call" && work != nullptr &&
               absl::SimpleAtod(fields[1], &number)) {
      work->calls.push_back({.times = number,
                             .place = fields[2],
                             .callees = {fields.begin() + 3, fields.end()}});
    } else {
      return InvalidArgumentErrorBuilder()
             << "\"" << line << "\" is no line of work_plugin.cc";
    }
  }
  return program;
}

BoundedReport FindUnboundedWork(WorkOfProgram program, const KnownCalls &known,
                                double most_steps) {
  AddDestructions(program);
  return Finder(program, known, most_steps).Find();
}

std::string ReportText(const BoundedReport &report) {
  std::string text = absl::StrCat(
      "coroutines: ", report.steps.size(),
      "\nfix: give what it does a maximum that the compiler can see, such as a "
      "check of the size before the loop, or hand it to a thread that may "
      "compute. If the work is bounded and the compiler cannot see it, add the "
      "function to a list with the reason (tools/bounded/work.txt says how)\n");
  for (const Unbounded &unbounded : report.unbounded) {
    absl::StrAppend(&text, "\n", unbounded.coroutine, " -> ", unbounded.cause,
                    "\n");
    for (std::string_view line : unbounded.path) {
      absl::StrAppend(&text, "    ", line, "\n");
    }
    if (unbounded.others > 0) {
      absl::StrAppend(&text, "    (and ", unbounded.others,
                      " more coroutines)\n");
    }
  }
  absl::StrAppend(&text, "\nthe most instructions between two waits:\n");
  for (const auto &[name, steps] : report.steps) {
    absl::StrAppendFormat(&text, "    %.0f %s\n", steps, name);
  }
  return text;
}

}  // namespace dcfs
