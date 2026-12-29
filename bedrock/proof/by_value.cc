// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/proof/by_value.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/base/attributes.h"
#include "absl/base/no_destructor.h"
#include "absl/container/flat_hash_map.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/status.h"
#include "re2/re2.h"

namespace bedrock {
namespace {

// The name of a value or a type, as RE2 takes it.
constexpr std::string_view kName = R"((%[\w.$-]+|%"[^"]*"))";

constexpr std::string_view kCopy = "@llvm.memcpy.p0.p0.i64(";

struct Layout {
  uint64_t size = 0;
  uint64_t alignment = 1;
};

struct Scalar {
  std::string_view type;
  Layout layout;
};

// One that another starts with comes after it.
constexpr std::array<Scalar, 10> kScalars = {{
    {.type = "i16", .layout = {.size = 2, .alignment = 2}},
    {.type = "i32", .layout = {.size = 4, .alignment = 4}},
    {.type = "i64", .layout = {.size = 8, .alignment = 8}},
    {.type = "i128", .layout = {.size = 16, .alignment = 16}},
    {.type = "i8", .layout = {.size = 1, .alignment = 1}},
    {.type = "i1", .layout = {.size = 1, .alignment = 1}},
    {.type = "ptr", .layout = {.size = 8, .alignment = 8}},
    {.type = "float", .layout = {.size = 4, .alignment = 4}},
    {.type = "double", .layout = {.size = 8, .alignment = 8}},
    {.type = "x86_fp80", .layout = {.size = 16, .alignment = 16}},
}};

uint64_t RoundUp(uint64_t size, uint64_t alignment) {
  return (size + alignment - 1) / alignment * alignment;
}

// The layouts of a module's types on x86-64.
class Types {
 public:
  void Define(std::string_view name, std::string_view type) {
    named_.insert_or_assign(name, type);
  }

  bool Has(std::string_view name) const { return named_.contains(name); }

  // The layout of the type `text` starts with, which is taken from it.
  // NOLINTNEXTLINE(misc-no-recursion): types hold types
  absl::StatusOr<Layout> Take(std::string_view &text) const {
    static const absl::NoDestructor<RE2> kNamed(kName);
    std::string_view name;
    if (RE2::Consume(&text, *kNamed, &name)) {
      auto it = named_.find(name);
      if (it == named_.end()) {
        return InternalErrorBuilder() << "no definition of the type " << name;
      }
      std::string_view type = it->second;
      return Take(type);
    }
    for (const Scalar &scalar : kScalars) {
      if (absl::ConsumePrefix(&text, scalar.type)) return scalar.layout;
    }
    if (absl::ConsumePrefix(&text, "[")) return TakeArray(text);
    if (absl::ConsumePrefix(&text, "<{")) return TakeFields(text, true);
    if (absl::ConsumePrefix(&text, "{")) return TakeFields(text, false);
    return InternalErrorBuilder()
           << "the size of a type is not known: " << text;
  }

 private:
  // NOLINTNEXTLINE(misc-no-recursion): types hold types
  absl::StatusOr<Layout> TakeArray(std::string_view &text) const {
    static const absl::NoDestructor<RE2> kLength(R"((\d+) x )");
    uint64_t length = 0;
    if (!RE2::Consume(&text, *kLength, &length)) {
      return InternalErrorBuilder() << "an array is not read: " << text;
    }
    ASSIGN_OR_RETURN(Layout layout, Take(text));
    if (!absl::ConsumePrefix(&text, "]")) {
      return InternalErrorBuilder() << "an array does not end: " << text;
    }
    layout.size *= length;
    return layout;
  }

  // NOLINTNEXTLINE(misc-no-recursion): types hold types
  absl::StatusOr<Layout> TakeFields(std::string_view &text, bool packed) const {
    Layout all;
    std::string_view end = packed ? "}>" : "}";
    while (true) {
      while (absl::ConsumePrefix(&text, " ") ||
             absl::ConsumePrefix(&text, ",")) {
      }
      if (absl::ConsumePrefix(&text, end)) break;
      ASSIGN_OR_RETURN(Layout field, Take(text));
      if (packed) field.alignment = 1;
      all.size = RoundUp(all.size, field.alignment) + field.size;
      all.alignment = std::max(all.alignment, field.alignment);
    }
    all.size = RoundUp(all.size, all.alignment);
    return all;
  }

  absl::flat_hash_map<std::string, std::string> named_;
};

struct Argument {
  std::string_view name;
  std::string copy;
};

// The arguments by value of the function that `line` starts to define, and
// into `copies` the text that copies them.
absl::StatusOr<std::vector<Argument>> ByValue(std::string_view line,
                                              const Types &types,
                                              std::string &copies) {
  static const absl::NoDestructor<RE2> kByValue(R"(\bbyval\()");
  // What stands between the type and the name: other attributes.
  static const absl::NoDestructor<RE2> kRest(absl::StrCat(
      R"(\)(?: align (\d+))?(?: [a-z_]+(?:\((?:[^()]|\([^()]*\))*\))?)* )",
      kName));
  std::vector<Argument> arguments;
  while (RE2::FindAndConsume(&line, *kByValue)) {
    std::string_view type = line;
    ASSIGN_OR_RETURN(Layout layout, types.Take(line));
    type.remove_suffix(line.size());
    std::string_view alignment;
    std::string_view name;
    if (!RE2::Consume(&line, *kRest, &alignment, &name)) {
      return InternalErrorBuilder()
             << "an argument by value is not read: " << line;
    }
    if (types.Has(name)) {
      return InternalErrorBuilder()
             << "a type and an argument are both " << name;
    }
    std::string align =
        absl::StrCat("align ", alignment.empty() ? "1" : alignment);
    std::string copy = absl::StrCat("%by_value.", arguments.size() + 1);
    absl::StrAppend(&copies, "  ", copy, " = alloca ", type, ", ", align,
                    "\n  call void ", kCopy, "ptr ", align, " ", copy, ", ptr ",
                    align, " ", name, ", i64 ", layout.size, ", i1 false)\n");
    arguments.push_back({.name = name, .copy = std::move(copy)});
  }
  return arguments;
}

// `line` of the function's body, with the copies for the arguments.
std::string UseCopies(std::string_view line,
                      const std::vector<Argument> &arguments) {
  // A string is taken whole: there is no name in it.
  static const absl::NoDestructor<RE2> kUpToName(
      absl::StrCat(R"(((?:[^%"]|"[^"]*")*))", kName));
  std::string used;
  std::string_view before;
  std::string_view name;
  while (RE2::Consume(&line, *kUpToName, &before, &name)) {
    auto it = std::ranges::find(arguments, name, &Argument::name);
    absl::StrAppend(&used, before,
                    it == arguments.end() ? name : std::string_view(it->copy));
  }
  absl::StrAppend(&used, line);
  return used;
}

// What the lines of a module become, each in turn.
class Copier {
 public:
  explicit Copier(const Types &types ABSL_ATTRIBUTE_LIFETIME_BOUND)
      : types_(types) {}

  absl::Status Add(std::string_view line) {
    if (line.starts_with("define ")) {
      ASSIGN_OR_RETURN(arguments_, ByValue(line, types_, copies_));
      Append(line);
      return absl::OkStatus();
    }
    if (line == "}") arguments_.clear();
    if (arguments_.empty()) {
      Append(line);
      return absl::OkStatus();
    }
    // Its first block starts with the copies, or with its label.
    static const absl::NoDestructor<RE2> kLabel(R"re(^([\w.$-]+|"[^"]*"):)re");
    if (!copies_.empty() && !RE2::PartialMatch(line, *kLabel)) {
      absl::StrAppend(&made_, copies_);
      copies_.clear();
    }
    Append(UseCopies(line, arguments_));
    return absl::OkStatus();
  }

  std::string Made() && { return std::move(made_); }

 private:
  void Append(std::string_view line) { absl::StrAppend(&made_, line, "\n"); }

  const Types &types_;
  std::string made_;
  // Those of the function that the last line is of, and the text that copies
  // them, until it is written.
  std::vector<Argument> arguments_;
  std::string copies_;
};

}  // namespace

absl::StatusOr<std::string> CopyByValueArguments(std::string_view module) {
  static const absl::NoDestructor<RE2> kType(
      absl::StrCat("^", kName, " = type (.*)"));
  std::vector<std::string_view> lines =
      absl::StrSplit(absl::StripSuffix(module, "\n"), '\n');
  Types types;
  for (std::string_view line : lines) {
    std::string_view name;
    std::string_view type;
    if (RE2::PartialMatch(line, *kType, &name, &type)) types.Define(name, type);
  }
  Copier copier(types);
  for (std::string_view line : lines) RETURN_IF_ERROR(copier.Add(line));
  std::string made = std::move(copier).Made();
  if (absl::StrContains(made, kCopy) &&
      !RE2::PartialMatch(made,
                         R"((?m)^declare .*@llvm\.memcpy\.p0\.p0\.i64\()")) {
    absl::StrAppend(&made, "declare void ", kCopy, "ptr, ptr, i64, i1)\n");
  }
  return made;
}

}  // namespace bedrock
