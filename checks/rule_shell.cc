// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/rule_shell.h"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_replace.h"
#include "checks/shell_statement.h"
#include "checks/source_tree.h"
#include "checks/starlark.h"
#include "checks/tree_refusal.h"
#include "groundrules/refusal.h"

namespace groundrules {
namespace {

bool IsBazelFile(std::string_view path) {
  return path.ends_with(".bzl") || BaseName(path) == "BUILD" ||
         BaseName(path) == "BUILD.bazel";
}

// Whether the genrule `call` has a command of several statements.
bool HasSeveralStatements(const StarlarkNode &call) {
  for (std::string_view argument : {"cmd", "cmd_bash"}) {
    const StarlarkNode *command = KeywordArgument(call, argument);
    if (command == nullptr) continue;
    // One string may begin with a newline; that of a `"\n".join()` is not
    // stripped.
    std::string shell = command->kind == StarlarkKind::kString ? "" : ":";
    for (const StarlarkNode *part :
         NodesOfKind(*command, StarlarkKind::kString)) {
      absl::StrAppend(&shell, part->text);
    }
    // `$$` is a dollar to the shell.
    if (!IsOneShellStatement(absl::StrReplaceAll(shell, {{"$$", "$"}}))) {
      return true;
    }
  }
  return false;
}

// Whether `call` makes a target of a shell script.
bool MakesAShellTarget(const StarlarkNode &call) {
  std::string_view name = CalledName(call);
  return name == "sh_binary" || name == "sh_library" || name == "sh_test";
}

}  // namespace

std::vector<TreeRefusal> ShellInRules(const SourceTree &tree) {
  std::vector<TreeRefusal> refusals;
  for (const SourceFile &file : FilesOf(tree, IsBazelFile)) {
    absl::StatusOr<StarlarkNode> root = ParseStarlark(file.text);
    // ExplicitTestTier reports a file that does not parse.
    StarlarkNode block = root.ok() ? *std::move(root) : StarlarkNode();
    for (const StarlarkNode *call : NodesOfKind(block, StarlarkKind::kCall)) {
      std::string place = absl::StrCat(file.path, ":", call->line);
      Phrase fix(
          "make the command one statement, or a program in C++ that the rule "
          "runs");
      Rule rule("docs/rules/style/cpp-over-shell.md");
      if (CalledName(*call) == "run_shell") {
        refusals.push_back(
            {.path = file.path,
             .refusal =
                 Refusal(Phrase::About(place, "calls run_shell"), fix, rule)});
      } else if (MakesAShellTarget(*call)) {
        refusals.push_back(
            {.path = file.path,
             .refusal = Refusal(
                 Phrase::About(place, "has a target that is a shell script"),
                 Phrase("write the program or the test in C++"), rule)});
      } else if (CalledName(*call) == "genrule" &&
                 HasSeveralStatements(*call)) {
        refusals.push_back(
            {.path = file.path,
             .refusal = Refusal(Phrase::About(place,
                                              "has a genrule whose command is "
                                              "more than one statement"),
                                fix, rule)});
      }
    }
  }
  return refusals;
}

}  // namespace groundrules
