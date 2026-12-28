// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/twin_tests.h"

#include <array>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/nullability.h"
#include "absl/container/btree_map.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "checks/source_tree.h"
#include "checks/starlark.h"
#include "checks/tree_refusal.h"
#include "groundrules/refusal.h"

namespace groundrules {
namespace {

constexpr Rule kRule("docs/rules/style/test-each-behaviour-one-way.md");

// Whether the argument `name` leaves what a test runs as it is.
bool IsBesideTheTest(std::string_view name) {
  static constexpr auto kNames =
      std::to_array<std::string_view>({"flaky", "name", "shard_count", "size",
                                       "tags", "timeout", "visibility"});
  return absl::c_linear_search(kNames, name);
}

bool IsManual(const StarlarkNode &call) {
  const StarlarkNode *tags = KeywordArgument(call, "tags");
  return tags != nullptr &&
         absl::c_any_of(NodesOfKind(*tags, StarlarkKind::kString),
                        [](const StarlarkNode *absl_nonnull tag) {
                          return tag->text == "manual";
                        });
}

// What `node` says, the same for two only if they say the same: each node with
// how many children follow it.
std::string Spelled(const StarlarkNode &node) {
  std::string spelled;
  std::vector<const StarlarkNode *absl_nonnull> left = {&node};
  while (!left.empty()) {
    const StarlarkNode &next = *left.back();
    left.pop_back();
    absl::StrAppend(&spelled, next.kind, ":", next.text.size(), ":", next.text,
                    ":", next.children.size(), ";");
    for (const StarlarkNode &child : next.children) left.push_back(&child);
  }
  return spelled;
}

// What the test `call` runs, with its arguments in the order of their names.
std::string WhatRuns(const StarlarkNode &call) {
  std::vector<std::string> parts;
  for (const StarlarkNode &child : call.children) {
    if (child.kind == StarlarkKind::kKeyword && IsBesideTheTest(child.text)) {
      continue;
    }
    parts.push_back(Spelled(child));
  }
  absl::c_sort(parts);
  return absl::StrJoin(parts, "");
}

std::string_view NameOf(const StarlarkNode &call) {
  const StarlarkNode *name = KeywordArgument(call, "name");
  return name == nullptr ? "" : std::string_view(name->text);
}

void JudgeFile(const std::string &path, const StarlarkNode &file,
               std::vector<TreeRefusal> &refusals) {
  absl::btree_map<std::string, std::string_view> first_of;
  for (const StarlarkNode *call : NodesOfKind(file, StarlarkKind::kCall)) {
    if (!CalledName(*call).ends_with("_test") || IsManual(*call)) continue;
    auto [first, is_new] = first_of.try_emplace(WhatRuns(*call), NameOf(*call));
    if (is_new) continue;
    refusals.push_back(
        {.path = path,
         .refusal = Refusal(
             Phrase::About(absl::StrCat(path, ":", call->line), "declares ",
                           NameOf(*call), ", which runs what ", first->second,
                           " runs"),
             Phrase("delete one of them, or give it the argument in which it "
                    "was to differ"),
             kRule)});
  }
}

}  // namespace

std::vector<TreeRefusal> TwinTests(const SourceTree &tree) {
  std::vector<TreeRefusal> refusals;
  for (const auto &[path, text] : FilesOf(tree, [](std::string_view path) {
         return BaseName(path) == "BUILD" || BaseName(path) == "BUILD.bazel";
       })) {
    absl::StatusOr<StarlarkNode> file = ParseStarlark(text);
    // ExplicitTestTier reports a file that does not parse.
    StarlarkNode block = file.ok() ? *std::move(file) : StarlarkNode();
    JudgeFile(path, block, refusals);
  }
  return refusals;
}

}  // namespace groundrules
