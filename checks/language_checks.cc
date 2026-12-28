// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/language_checks.h"

#include <array>
#include <string>
#include <string_view>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/no_destructor.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "checks/source_tree.h"
#include "checks/starlark.h"
#include "groundrules/refusal.h"
#include "re2/re2.h"

namespace groundrules {
namespace {

constexpr Rule kCppOverShell("docs/rules/style/cpp-over-shell.md");
constexpr Rule kFreezePython("docs/rules/style/freeze-python.md");

// Markdown shows a shebang as documentation, and the notes that are data quote
// one.
constexpr std::array<std::string_view, 3> kShebangQuoters = {".md", ".jsonl",
                                                             ".tsv"};

constexpr std::array<std::string_view, 3> kShellSuffixes = {".sh", ".sh.tpl",
                                                            ".bash"};

bool EndsWithOneOf(std::string_view path, const auto &suffixes) {
  return absl::c_any_of(suffixes, [path](std::string_view suffix) {
    return path.ends_with(suffix);
  });
}

// Whether `line`, the first of a file, is a shebang that names a shell,
// directly or through env.
bool IsShellShebang(std::string_view line) {
  static const absl::NoDestructor<RE2> kShell(
      R"(\b(?:busybox[ \t]+sh|zsh|ksh|dash|ash|bash|sh)\b)");
  return line.starts_with("#!") && RE2::PartialMatch(line, *kShell);
}

// How many shebangs of a shell `line` holds, wherever they stand in it.
int CountShebangs(std::string_view line) {
  static const absl::NoDestructor<RE2> kShebang(
      R"(#![ \t]*(?:(?:/[\w.+-]+)*/env[ \t]+)"
      R"((?:[^ \t"'\\\n]+[ \t]+)*?(?:(?:/[\w.+-]+)*/)?|(?:/[\w.+-]*)*/)?)"
      R"((?:busybox[ \t]+a?sh|zsh|ksh|dash|ash|bash|sh)\b)");
  int count = 0;
  while (RE2::FindAndConsume(&line, *kShebang)) {
    // `/bin/sh-x` is another program.
    if (!line.starts_with('-')) ++count;
  }
  return count;
}

bool IsStarlark(std::string_view path) {
  return path.ends_with(".bzl") || BaseName(path) == "BUILD" ||
         BaseName(path) == "BUILD.bazel";
}

}  // namespace

std::vector<Refusal> ShellInTheTree(std::string_view path,
                                    std::string_view text) {
  if (EndsWithOneOf(path, kShebangQuoters)) return {};
  std::vector<Refusal> refusals;
  int number = 0;
  bool is_script = EndsWithOneOf(path, kShellSuffixes);
  for (std::string_view line : TextLines(text)) {
    ++number;
    // The first line of a script is its shebang, not text that it holds.
    if (number == 1 && IsShellShebang(line)) {
      is_script = true;
      continue;
    }
    for (int i = CountShebangs(line); i > 0; --i) {
      refusals.emplace_back(
          Phrase::About(absl::StrCat(path, ":", number),
                        "holds the shebang of a shell"),
          Phrase("write it in C++ (a script held in a string is shell all the "
                 "same)"),
          kCppOverShell);
    }
  }
  if (is_script) {
    refusals.emplace_back(Phrase::About(path, "is a shell script"),
                          Phrase("write it in C++ (a cc_binary or cc_test)"),
                          kCppOverShell);
  }
  return refusals;
}

std::vector<Refusal> ShellSleeps(std::string_view path, std::string_view text) {
  static const absl::NoDestructor<RE2> kSleep(
      R"((?:^|[\s;&|(`])sleep\s+["$0-9])");
  static const absl::NoDestructor<RE2> kComment(R"((?:^|\s)#.*)");
  std::vector<Refusal> refusals;
  int number = 0;
  for (std::string_view line : TextLines(text)) {
    ++number;
    std::string code(line);
    RE2::Replace(&code, *kComment, "");
    if (!RE2::PartialMatch(code, *kSleep)) continue;
    refusals.emplace_back(
        Phrase::About(absl::StrCat(path, ":", number),
                      "waits by the clock, with `sleep`"),
        Phrase("wait for the event: a pidfd, a lock, a read from a fifo that "
               "blocks, or `wait`"),
        Rule("docs/rules/style/no-timers.md"));
  }
  return refusals;
}

bool MayAddPython(std::string_view path) {
  return path.ends_with(".py") || IsStarlark(path);
}

std::vector<Refusal> PythonFrozen(std::string_view path,
                                  std::string_view text) {
  constexpr Literal kFix("write it in C++");
  if (path.ends_with(".py")) {
    return {Refusal(Phrase::About(path, "is new Python"), Phrase(kFix),
                    kFreezePython)};
  }
  // Most files have no such target, and need not parse.
  if (!absl::StrContains(text, "py_binary") &&
      !absl::StrContains(text, "py_library")) {
    return {};
  }
  absl::StatusOr<StarlarkNode> file = ParseStarlark(text);
  if (!file.ok()) {
    return {Refusal(
        Phrase::About(
            path, "does not parse, so its targets cannot be read: ",
            file.status().ToString(absl::StatusToStringMode::kWithNoExtraData)),
        Phrase("make it valid Starlark"), kFreezePython)};
  }
  std::vector<Refusal> refusals;
  for (const StarlarkNode *call : NodesOfKind(*file, StarlarkKind::kCall)) {
    std::string_view rule = CalledName(*call);
    if (rule != "py_binary" && rule != "py_library") continue;
    const StarlarkNode *name = KeywordArgument(*call, "name");
    refusals.emplace_back(
        Phrase::About(absl::StrCat(path, ":", call->line), "adds Python, a ",
                      rule,
                      name != nullptr && name->kind == StarlarkKind::kString
                          ? absl::StrCat(" named ", name->text)
                          : ""),
        Phrase(kFix), kFreezePython);
  }
  return refusals;
}

}  // namespace groundrules
