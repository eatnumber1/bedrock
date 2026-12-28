// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/blocking/blocking_calls.h"

#include <cxxabi.h>

#include <cstddef>
#include <cstdlib>
#include <deque>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/base/no_destructor.h"
#include "absl/base/nullability.h"
#include "absl/container/btree_set.h"
#include "absl/container/flat_hash_map.h"
#include "absl/container/flat_hash_set.h"
#include "absl/status/status.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/status.h"
#include "re2/re2.h"
#include "tools/blocking/call_graph.h"

namespace dcfs {
namespace {

// The length of the bracket that `text` begins with, up to the one that closes
// it. The arrow of a return type closes nothing.
size_t BracketLength(std::string_view text) {
  int depth = 0;
  char before = ' ';
  for (size_t i = 0; i < text.size(); ++i) {
    bool arrow = before == '-' && text[i] == '>';
    before = text[i];
    if (absl::StrContains("(<[{", before)) {
      ++depth;
    } else if (absl::StrContains(")>]}", before) && !arrow) {
      --depth;
    }
    if (depth == 0) {
      return i + 1;
    }
  }
  return text.size();
}

// `name` less its arguments, those of templates and the ABI tags.
std::string WithoutBrackets(std::string_view name) {
  static const absl::NoDestructor<RE2> kOperator(
      R"(^operator(?:\(\)|\[\]|[-<>=!+*/%&|^~,]+)?)");
  static const absl::NoDestructor<RE2> kAnonymous(
      R"(^\(anonymous namespace\)::)");
  std::string plain;
  while (!name.empty()) {
    std::string_view taken = name;
    if (RE2::Consume(&name, *kOperator)) {
      absl::StrAppend(&plain, taken.substr(0, taken.size() - name.size()));
    } else if (RE2::Consume(&name, *kAnonymous)) {
      continue;
    } else if (absl::StrContains("(<[{", name.front())) {
      name.remove_prefix(BracketLength(name));
    } else {
      plain += name.front();
      name.remove_prefix(1);
    }
  }
  return plain;
}

// Frees what the C++ runtime allocated with malloc.
struct Free {
  void operator()(void *absl_nullable memory) const { std::free(memory); }
};

class Finder {
 public:
  Finder(const CallGraph &graph, const KnownCalls &known)
      : graph_(graph), known_(known) {}

  BlockingReport Find() &&;

 private:
  // A use, and the symbol of the definition that has it.
  struct UseOf {
    std::string_view user;
    const Use *absl_nullable use = nullptr;
  };

  std::string_view Plain(std::string_view symbol);
  Waiting Known(std::string_view symbol) { return known_.Find(Plain(symbol)); }
  bool IsFollowed(std::string_view symbol);
  std::string PathLine(const Use &use);
  void FindWays();
  void AddCallsOf(std::string_view symbol, const Definition &coroutine);
  void ReadReached();
  void AddUnknown(const UseOf &last);

  const CallGraph &graph_;
  const KnownCalls &known_;
  absl::flat_hash_map<std::string_view, std::string> plain_;
  // For each function that leads to one that waits, the use to follow.
  absl::flat_hash_map<std::string_view, const Use *absl_nonnull> ways_;
  // For each function that a coroutine reaches, the use that did first.
  absl::flat_hash_map<std::string_view, UseOf> reached_;
  BlockingReport report_;
};

std::string_view Finder::Plain(std::string_view symbol) {
  auto entry = plain_.find(symbol);
  if (entry == plain_.end()) {
    entry = plain_.emplace(symbol, PlainName(symbol)).first;
  }
  return entry->second;
}

// Whether the uses of the definition count for whoever uses it.
bool Finder::IsFollowed(std::string_view symbol) {
  auto definition = graph_.definitions.find(symbol);
  return definition != graph_.definitions.end() &&
         !definition->second.coroutine && Known(symbol) == Waiting::kUnknown;
}

std::string Finder::PathLine(const Use &use) {
  return absl::StrCat(use.place.empty() ? "(no place)" : use.place, ": ",
                      Plain(use.name));
}

// From the functions that wait back to those that use them, so that the way
// found first is the shortest.
void Finder::FindWays() {
  absl::flat_hash_map<std::string_view, std::vector<UseOf>> users;
  std::deque<std::string_view> left;
  for (const auto &[symbol, definition] : graph_.definitions) {
    for (const Use &use : definition.uses) {
      std::vector<UseOf> &others = users[use.name];
      if (others.empty() && Known(use.name) == Waiting::kWaits) {
        left.push_back(use.name);
      }
      others.push_back({.user = symbol, .use = &use});
    }
  }
  while (!left.empty()) {
    for (const auto &[user, use] : users[left.front()]) {
      if (IsFollowed(user) && ways_.try_emplace(user, use).second) {
        left.push_back(user);
      }
    }
    left.pop_front();
  }
}

void Finder::AddCallsOf(std::string_view symbol, const Definition &coroutine) {
  absl::flat_hash_set<std::string_view> seen;
  for (const Use &first : coroutine.uses) {
    bool waits = Known(first.name) == Waiting::kWaits;
    if ((!waits && !ways_.contains(first.name)) ||
        !seen.insert(first.name).second) {
      continue;
    }
    const Use *absl_nonnull use = &first;
    std::vector<std::string> path = {PathLine(*use)};
    while (Known(use->name) != Waiting::kWaits) {
      use = ways_.at(use->name);
      path.push_back(PathLine(*use));
    }
    report_.calls.push_back({.coroutine = std::string(Plain(symbol)),
                             .call = std::string(Plain(use->name)),
                             .path = std::move(path)});
  }
}

// Reads all that the coroutines reach, the nearest first.
void Finder::ReadReached() {
  absl::btree_set<std::string> places;
  std::deque<std::string_view> left;
  for (const auto &[symbol, definition] : graph_.definitions) {
    if (definition.coroutine) {
      left.push_back(symbol);
    }
  }
  while (!left.empty()) {
    std::string_view user = left.front();
    left.pop_front();
    const Definition &definition = graph_.definitions.find(user)->second;
    places.insert(definition.pointer_calls.begin(),
                  definition.pointer_calls.end());
    for (const Use &use : definition.uses) {
      UseOf by = {.user = user, .use = &use};
      if (!reached_.try_emplace(use.name, by).second) {
        continue;
      }
      if (IsFollowed(use.name)) {
        left.push_back(use.name);
      } else if (Known(use.name) == Waiting::kUnknown &&
                 (graph_.declared.contains(use.name) ||
                  use.name == kInlineSyscall)) {
        AddUnknown(by);
      }
    }
  }
  report_.pointer_calls.assign(places.begin(), places.end());
}

void Finder::AddUnknown(const UseOf &last) {
  std::deque<std::string> path = {PathLine(*last.use)};
  std::string_view user = last.user;
  while (!graph_.definitions.find(user)->second.coroutine) {
    const UseOf &before = reached_.at(user);
    path.push_front(PathLine(*before.use));
    user = before.user;
  }
  report_.unknown.push_back({.coroutine = std::string(Plain(user)),
                             .call = std::string(Plain(last.use->name)),
                             .path = {path.begin(), path.end()}});
}

BlockingReport Finder::Find() && {
  FindWays();
  for (const auto &[symbol, definition] : graph_.definitions) {
    if (definition.coroutine) {
      ++report_.coroutines;
      AddCallsOf(symbol, definition);
    }
  }
  ReadReached();
  return std::move(report_);
}

void AppendCall(const BlockingCall &call, std::string_view note,
                std::string &text) {
  absl::StrAppend(&text, "\n", call.coroutine, " -> ", call.call, note, "\n");
  for (std::string_view line : call.path) {
    absl::StrAppend(&text, "    ", line, "\n");
  }
}

}  // namespace

absl::Status KnownCalls::Add(std::string_view list) {
  static const absl::NoDestructor<RE2> kLine(
      R"((waits|never|accept)\|([^|*]*[^|*\s])(\*?)(?:\|(.*\S.*))?)");
  for (std::string_view line : absl::StrSplit(list, '\n')) {
    if (line.empty() || absl::StartsWith(line, "#")) {
      continue;
    }
    std::string kind;
    std::string name;
    std::string star;
    std::string reason;
    if (!RE2::FullMatch(line, *kLine, &kind, &name, &star, &reason) ||
        (kind == "accept") == reason.empty()) {
      return InvalidArgumentErrorBuilder()
             << "\"" << line
             << "\" is none of waits|NAME, never|NAME and accept|NAME|REASON";
    }
    Waiting waiting = Waiting::kAccepted;
    if (kind != "accept") {
      waiting = kind == "waits" ? Waiting::kWaits : Waiting::kNever;
    }
    (star.empty() ? names_ : prefixes_)[name] = waiting;
  }
  return absl::OkStatus();
}

Waiting KnownCalls::Find(std::string_view name) const {
  auto exact = names_.find(name);
  if (exact == names_.end()) {
    exact = names_.find(absl::StripSuffix(name, "64"));
  }
  if (exact != names_.end()) {
    return exact->second;
  }
  // The longest prefix of the list that `name` has.
  for (size_t length = name.size(); length > 0; --length) {
    auto prefix = prefixes_.find(name.substr(0, length));
    if (prefix != prefixes_.end()) {
      return prefix->second;
    }
  }
  return Waiting::kUnknown;
}

std::string PlainName(std::string_view symbol) {
  static const absl::NoDestructor<RE2> kInline(R"(\b(?:__1|lts_\d+)::)");
  static const absl::NoDestructor<RE2> kAfter(R"((?: const| volatile| &&?)+$)");
  // Without its _Z it may be read as a type's: a is char.
  if (!absl::StartsWith(symbol, "_Z")) {
    return std::string(symbol);
  }
  int status = 0;
  std::unique_ptr<char, Free> demangled(abi::__cxa_demangle(
      std::string(symbol).c_str(), nullptr, nullptr, &status));
  if (status != 0 || demangled == nullptr) {
    return std::string(symbol);
  }
  std::string plain = WithoutBrackets(demangled.get());
  RE2::GlobalReplace(&plain, *kInline, "");
  RE2::Replace(&plain, *kAfter, "");
  // A function template's name has its result before it.
  size_t space = plain.rfind(' ', plain.find("operator"));
  if (space != std::string::npos) {
    plain.erase(0, space + 1);
  }
  bool global =
      !absl::StrContains(plain, "::") && !absl::StartsWith(plain, "operator");
  return global ? absl::StrCat("::", plain) : plain;
}

BlockingReport FindBlockingCalls(const CallGraph &graph,
                                 const KnownCalls &known) {
  return Finder(graph, known).Find();
}

std::string ReportText(const BlockingReport &report) {
  std::string text = absl::StrCat(
      "coroutines: ", report.coroutines,
      "\nfix: each is a call in a coroutine that may block its thread, and "
      "every "
      "coroutine there: await its namesake in co::syscalls, or "
      "co::Blocking(call). If it has to block here, "
      "bedrock::BlockOnPurpose(\"why\", call). If the call is not in a list "
      "of known calls, add it to one (tools/blocking/calls.txt says how)\n");
  for (const BlockingCall &call : report.calls) {
    AppendCall(call, "", text);
  }
  for (const BlockingCall &call : report.unknown) {
    AppendCall(call, " (not in a list of known calls)", text);
  }
  absl::StrAppend(&text, "\nnot followed, a call through a pointer: ",
                  report.pointer_calls.size(), "\n");
  for (std::string_view place : report.pointer_calls) {
    absl::StrAppend(&text, "    ", place, "\n");
  }
  return text;
}

}  // namespace dcfs
