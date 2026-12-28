// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/uncached_tests.h"

#include <array>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/nullability.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "checks/source_tree.h"
#include "checks/starlark.h"
#include "checks/tree_refusal.h"
#include "groundrules/refusal.h"

namespace groundrules {
namespace {

constexpr Rule kRule("docs/rules/style/everything-through-bazel.md");

bool IsUncachedTag(std::string_view tag) {
  static constexpr auto kTags = std::to_array<std::string_view>(
      {"exclusive", "external", "local", "no-cache", "no-remote",
       "no-remote-cache", "no-remote-exec", "no-sandbox", "requires-network"});
  return absl::c_linear_search(kTags, tag);
}

// Whether `label`, in the build file at `path`, is MODULE.bazel of the root.
bool IsModuleFile(std::string_view label, std::string_view path) {
  bool is_in_root = !absl::StrContains(path, '/');
  return label == "//:MODULE.bazel" ||
         (is_in_root && (label == "MODULE.bazel" || label == ":MODULE.bazel"));
}

// The strings of the argument `name` of `call`.
std::vector<const StarlarkNode *absl_nonnull> StringsOf(
    const StarlarkNode &call, std::string_view name) {
  const StarlarkNode *value = KeywordArgument(call, name);
  if (value == nullptr) return {};
  return NodesOfKind(*value, StarlarkKind::kString);
}

void JudgeCall(const std::string &path, const StarlarkNode &call,
               std::vector<TreeRefusal> &refusals) {
  for (const StarlarkNode *tag : StringsOf(call, "tags")) {
    if (!IsUncachedTag(tag->text)) continue;
    refusals.push_back(
        {.path = path,
         .refusal = Refusal(
             Phrase::About(absl::StrCat(path, ":", tag->line),
                           "has a target with the tag ", tag->text,
                           ", so its result is this machine's or is not kept"),
             Phrase("declare what the target needs, and take the tag off"),
             kRule)});
  }
  const StarlarkNode *local = KeywordArgument(call, "local");
  if (local != nullptr && local->text == "True") {
    refusals.push_back(
        {.path = path,
         .refusal = Refusal(
             Phrase::About(absl::StrCat(path, ":", local->line),
                           "has a target with `local = True`, so its result is "
                           "this machine's"),
             Phrase("declare what the target needs, and take the line out"),
             kRule)});
  }
  if (!CalledName(call).ends_with("_test")) return;
  for (const StarlarkNode *file : StringsOf(call, "data")) {
    if (!IsModuleFile(file->text, path)) continue;
    refusals.push_back(
        {.path = path,
         .refusal = Refusal(
             Phrase::About(absl::StrCat(path, ":", file->line),
                           "gives a test MODULE.bazel, by whose real path it "
                           "can read files that it does not declare"),
             Phrase("declare the files that the test reads. Where it reads "
                    "MODULE.bazel alone, a row says so"),
             kRule)});
  }
}

}  // namespace

std::vector<TreeRefusal> UncachedTests(const SourceTree &tree) {
  std::vector<TreeRefusal> refusals;
  for (const auto &[path, text] : FilesOf(tree, [](std::string_view path) {
         return BaseName(path) == "BUILD" || BaseName(path) == "BUILD.bazel" ||
                path.ends_with(".bzl");
       })) {
    absl::StatusOr<StarlarkNode> file = ParseStarlark(text);
    // ExplicitTestTier reports a file that does not parse.
    StarlarkNode block = file.ok() ? *std::move(file) : StarlarkNode();
    for (const StarlarkNode *call : NodesOfKind(block, StarlarkKind::kCall)) {
      JudgeCall(path, *call, refusals);
    }
  }
  return refusals;
}

}  // namespace groundrules
