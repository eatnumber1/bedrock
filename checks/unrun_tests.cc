// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/unrun_tests.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/no_destructor.h"
#include "absl/base/nullability.h"
#include "absl/container/btree_set.h"
#include "absl/container/flat_hash_set.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "checks/source_tree.h"
#include "checks/starlark.h"
#include "checks/tree_refusal.h"
#include "groundrules/refusal.h"
#include "re2/re2.h"

namespace groundrules {
namespace {

constexpr Rule kRule("docs/rules/style/everything-through-bazel.md");

bool IsBuildFile(std::string_view path) {
  return BaseName(path) == "BUILD" || BaseName(path) == "BUILD.bazel";
}

bool IsStarlark(std::string_view path) {
  return IsBuildFile(path) || path.ends_with(".bzl");
}

bool MayNameATest(std::string_view path) {
  return IsStarlark(path) || path.ends_with(".yml") || path.ends_with(".yaml");
}

// A file in Starlark. Without statements if it does not parse: ExplicitTestTier
// reports that.
StarlarkNode TreeOf(std::string_view text) {
  absl::StatusOr<StarlarkNode> file = ParseStarlark(text);
  return file.ok() ? *std::move(file) : StarlarkNode();
}

// The strings of a file in Starlark, without those that are statements, which
// only tell. Of one that does not parse, the whole text.
std::string StringsOf(std::string_view text) {
  StarlarkNode file = TreeOf(text);
  if (file.children.empty() && !ParseStarlark(text).ok()) {
    return std::string(text);
  }
  absl::flat_hash_set<const StarlarkNode *> statements;
  for (const StarlarkNode *block : NodesOfKind(file, StarlarkKind::kBlock)) {
    for (const StarlarkNode &statement : block->children) {
      statements.insert(&statement);
    }
  }
  std::string strings;
  for (const StarlarkNode *string : NodesOfKind(file, StarlarkKind::kString)) {
    if (!statements.contains(string)) {
      absl::StrAppend(&strings, string->text, "\n");
    }
  }
  return strings;
}

// A file in YAML without its comments, and those of the scripts in it.
std::string WithoutComments(std::string text) {
  static const absl::NoDestructor<RE2> kComment(R"((?m)(^|\s)#.*$)");
  RE2::GlobalReplace(&text, *kComment, "");
  return text;
}

// The names of the targets that `tree` names by a label with a colon.
absl::btree_set<std::string> NamedTargets(const SourceTree &tree) {
  static const absl::NoDestructor<RE2> kLabel(R"(:([\w.+=,@~-]+))");
  absl::btree_set<std::string> names;
  for (const auto &[path, text] : FilesOf(tree, MayNameATest)) {
    std::string labels =
        IsStarlark(path) ? StringsOf(text) : WithoutComments(std::string(text));
    std::string_view left = labels;
    std::string name;
    while (RE2::FindAndConsume(&left, *kLabel, &name)) names.insert(name);
  }
  return names;
}

// Whether `tags` has the tag, or one of `constants`, which hold it.
bool HasManual(const StarlarkNode &tags,
               const absl::btree_set<std::string> &constants) {
  return absl::c_any_of(NodesOfKind(tags, StarlarkKind::kString),
                        [](const StarlarkNode *absl_nonnull tag) {
                          return tag->text == "manual";
                        }) ||
         absl::c_any_of(NodesOfKind(tags, StarlarkKind::kName),
                        [&](const StarlarkNode *absl_nonnull name) {
                          return constants.contains(name->text);
                        });
}

// Adds to `constants` those of `file` that have the tag, by its name or by one
// of `constants`: each name of `A`, of `A["key"]` and of `A, B` before a `=`,
// and that of a load(), `A = "OF_ANOTHER_FILE"`.
void AddManualConstants(const StarlarkNode &file,
                        absl::btree_set<std::string> &constants) {
  for (const StarlarkNode &statement : file.children) {
    if (statement.kind != StarlarkKind::kAssign ||
        !HasManual(statement.children.back(), constants)) {
      continue;
    }
    for (const StarlarkNode *absl_nonnull name :
         NodesOfKind(statement.children.front(), StarlarkKind::kName)) {
      constants.insert(name->text);
    }
  }
  for (const StarlarkNode *load : CallsOf(file, "load")) {
    for (const StarlarkNode *absl_nonnull name :
         NodesOfKind(*load, StarlarkKind::kKeyword)) {
      if (constants.contains(name->children.front().text)) {
        constants.insert(name->text);
      }
    }
  }
}

// The constants of `tree` that hold the tag, by their names.
absl::btree_set<std::string> ManualConstants(const SourceTree &tree) {
  // Of bedrock's bitcode.bzl, which other projects load.
  absl::btree_set<std::string> constants = {"NOT_BUILT_NATIVELY"};
  std::vector<StarlarkNode> files;
  for (const auto &[path, text] : FilesOf(tree, IsStarlark)) {
    files.push_back(TreeOf(text));
  }
  // Again while there are more, as one may be made of another.
  size_t before = 0;
  while (before < constants.size()) {
    before = constants.size();
    for (const StarlarkNode &file : files) AddManualConstants(file, constants);
  }
  return constants;
}

// Whether one of `names` is `test`, or a target that a macro names after it.
bool IsNamed(const absl::btree_set<std::string> &names, std::string_view test) {
  std::string after = absl::StrCat(test, "_");
  auto next = names.lower_bound(after);
  return names.contains(std::string(test)) ||
         (next != names.end() && next->starts_with(after));
}

bool IsManual(const StarlarkNode &call,
              const absl::btree_set<std::string> &constants) {
  const StarlarkNode *tags = KeywordArgument(call, "tags");
  return tags != nullptr && HasManual(*tags, constants);
}

void JudgeFile(const std::string &path, const StarlarkNode &file,
               const absl::btree_set<std::string> &names,
               const absl::btree_set<std::string> &constants,
               std::vector<TreeRefusal> &refusals) {
  for (const StarlarkNode *call : NodesOfKind(file, StarlarkKind::kCall)) {
    const StarlarkNode *name = KeywordArgument(*call, "name");
    if (!CalledName(*call).ends_with("_test") || !IsManual(*call, constants) ||
        name == nullptr || name->kind != StarlarkKind::kString ||
        IsNamed(names, name->text)) {
      continue;
    }
    refusals.push_back(
        {.path = path,
         .refusal = Refusal(
             Phrase::About(absl::StrCat(path, ":", call->line), "declares ",
                           name->text,
                           " with the tag manual, and nothing names it, so "
                           "nothing runs it"),
             Phrase("take the tag off, or name the test in a test_suite or a "
                    "workflow that runs by itself. Where a macro finds it, a "
                    "row says so"),
             kRule)});
  }
}

}  // namespace

std::vector<TreeRefusal> UnrunTests(const SourceTree &tree) {
  std::vector<TreeRefusal> refusals;
  absl::btree_set<std::string> names = NamedTargets(tree);
  absl::btree_set<std::string> constants = ManualConstants(tree);
  for (const auto &[path, text] : FilesOf(tree, IsBuildFile)) {
    JudgeFile(path, TreeOf(text), names, constants, refusals);
  }
  return refusals;
}

}  // namespace groundrules
