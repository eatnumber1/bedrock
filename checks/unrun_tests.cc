// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/unrun_tests.h"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/no_destructor.h"
#include "absl/base/nullability.h"
#include "absl/container/btree_set.h"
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

bool MayNameATest(std::string_view path) {
  return IsBuildFile(path) || path.ends_with(".bzl") ||
         path.ends_with(".yml") || path.ends_with(".yaml");
}

// The names of the targets that `tree` names by a label with a colon.
absl::btree_set<std::string> NamedTargets(const SourceTree &tree) {
  static const absl::NoDestructor<RE2> kLabel(R"(:([\w.+=,@~-]+))");
  absl::btree_set<std::string> names;
  for (const auto &[path, text] : FilesOf(tree, MayNameATest)) {
    std::string_view left = text;
    std::string name;
    while (RE2::FindAndConsume(&left, *kLabel, &name)) names.insert(name);
  }
  return names;
}

// Whether one of `names` is `test`, or a target that a macro names after it.
bool IsNamed(const absl::btree_set<std::string> &names, std::string_view test) {
  std::string after = absl::StrCat(test, "_");
  auto next = names.lower_bound(after);
  return names.contains(std::string(test)) ||
         (next != names.end() && next->starts_with(after));
}

bool IsManual(const StarlarkNode &call) {
  const StarlarkNode *tags = KeywordArgument(call, "tags");
  return tags != nullptr &&
         absl::c_any_of(NodesOfKind(*tags, StarlarkKind::kString),
                        [](const StarlarkNode *absl_nonnull tag) {
                          return tag->text == "manual";
                        });
}

void JudgeFile(const std::string &path, const StarlarkNode &file,
               const absl::btree_set<std::string> &names,
               std::vector<TreeRefusal> &refusals) {
  for (const StarlarkNode *call : NodesOfKind(file, StarlarkKind::kCall)) {
    const StarlarkNode *name = KeywordArgument(*call, "name");
    if (!CalledName(*call).ends_with("_test") || !IsManual(*call) ||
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
  for (const auto &[path, text] : FilesOf(tree, IsBuildFile)) {
    absl::StatusOr<StarlarkNode> file = ParseStarlark(text);
    // ExplicitTestTier reports a file that does not parse.
    StarlarkNode block = file.ok() ? *std::move(file) : StarlarkNode();
    JudgeFile(path, block, names, refusals);
  }
  return refusals;
}

}  // namespace groundrules
