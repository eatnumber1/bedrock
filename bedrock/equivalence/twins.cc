// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/equivalence/twins.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>

#include "absl/container/btree_map.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"

namespace bedrock {
namespace {

constexpr std::string_view kLine = "\n; twin \"";
constexpr std::string_view kBetween = "\" \"";
// source: how LLVM writes that a struct has a name: %a = type { i32 }.
constexpr std::string_view kIsType = " = type ";

// The name at the beginning of `text`, behind its %, which it is taken from.
std::string_view TakeName(std::string_view &text) {
  // source: LLVM's language: what a name without quotation marks consists of.
  constexpr std::string_view kCharacters =
      "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789$._-";
  bool is_quoted = absl::ConsumePrefix(&text, "\"");
  size_t end = is_quoted ? text.find('"') : text.find_first_not_of(kCharacters);
  std::string_view name = text.substr(0, end);
  text.remove_prefix(name.size());
  if (is_quoted) absl::ConsumePrefix(&text, "\"");
  return name;
}

// What stands behind the name of each struct.
absl::btree_map<std::string, std::string_view> MembersIn(
    std::string_view text) {
  absl::btree_map<std::string, std::string_view> members;
  for (std::string_view line : absl::StrSplit(text, '\n')) {
    // source: llvm-dis writes the types before all that has one.
    if (line.starts_with('@') || line.starts_with("define ")) break;
    if (!absl::ConsumePrefix(&line, "%")) continue;
    std::string name(TakeName(line));
    absl::ConsumePrefix(&line, kIsType);
    members.emplace(name, line);
  }
  return members;
}

}  // namespace

std::string_view StructStem(std::string_view name) {
  for (;;) {
    if (absl::ConsumeSuffix(&name, ".base")) continue;
    size_t end = name.find_last_not_of("0123456789");
    if (end == std::string_view::npos || end + 1 == name.size() ||
        name[end] != '.') {
      return name;
    }
    name = name.substr(0, end);
  }
}

// NOLINTBEGIN(misc-no-recursion): it goes as deep as structs are in structs.
int TwinFinder::ShapeOf(
    const std::string &name,
    const absl::btree_map<std::string, std::string_view> &members,
    Shapes &shapes) {
  if (auto found = shapes.find(name); found != shapes.end()) {
    return found->second;
  }
  std::string_view rest = members.at(name);
  // Of one without members nothing is known but its name.
  std::string shape = rest == "opaque" ? absl::StrCat("%", name) : "";
  for (size_t at = rest.find('%'); at != std::string_view::npos;
       at = rest.find('%')) {
    absl::StrAppend(&shape, rest.substr(0, at), "#");
    rest.remove_prefix(at + 1);
    absl::StrAppend(&shape,
                    ShapeOf(std::string(TakeName(rest)), members, shapes));
  }
  absl::StrAppend(&shape, rest);
  int next = static_cast<int>(shapes_.size());
  int number = shapes_.try_emplace(std::move(shape), next).first->second;
  shapes.emplace(name, number);
  return number;
}
// NOLINTEND(misc-no-recursion)

TwinFinder::Shapes TwinFinder::ShapesIn(std::string_view text) {
  absl::btree_map<std::string, std::string_view> members = MembersIn(text);
  Shapes shapes;
  for (const auto &[name, line] : members) ShapeOf(name, members, shapes);
  return shapes;
}

TwinFinder::TwinFinder(std::string_view linked) {
  for (auto &[name, shape] : ShapesIn(linked)) kept_[shape].push_back(name);
}

void TwinFinder::Add(std::string_view file) {
  for (const auto &[name, shape] : ShapesIn(file)) {
    auto found = kept_.find(shape);
    if (found == kept_.end()) continue;
    // Of several, nothing says which one it was given.
    for (const std::string &kept : found->second) {
      if (StructStem(kept) != StructStem(name)) twins_[kept].insert(name);
    }
  }
}

std::string TwinLines(const Twins &twins) {
  std::string lines;
  for (const auto &[kept, others] : twins) {
    for (const std::string &lost : others) {
      absl::StrAppend(&lines, kLine, kept, kBetween, lost, "\"");
    }
  }
  return lines.empty() ? "" : absl::StrCat(lines, "\n");
}

Twins TwinsIn(std::string_view program) {
  Twins twins;
  for (size_t at = program.find(kLine); at != std::string_view::npos;
       at = program.find(kLine, at + 1)) {
    std::string_view line = program.substr(at + kLine.size());
    line = line.substr(0, line.find('\n'));
    absl::ConsumeSuffix(&line, "\"");
    std::pair<std::string, std::string> names = absl::StrSplit(line, kBetween);
    twins[names.first].insert(names.second);
  }
  return twins;
}

bool NamesMayBeLost(std::string_view program) {
  // source: the name that LLVM's LTO gives to what it puts together, in lld
  // too.
  constexpr std::string_view kLinkedByLto =
      "\nsource_filename = \"ld-temp.o\"\n";
  auto has = [&](std::string_view line) {
    return program.starts_with(line.substr(1)) ||
           absl::StrContains(program, line);
  };
  return (has(kLinkedByLlvmLink) || has(kLinkedByLto)) &&
         !absl::StrContains(program, kNamesWereRead);
}

}  // namespace bedrock
