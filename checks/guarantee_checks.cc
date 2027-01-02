// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/nullability.h"
#include "absl/container/flat_hash_set.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "checks/guarantee_checks.h"
#include "checks/starlark.h"
#include "groundrules/refusal.h"

namespace groundrules {
namespace {

constexpr Rule kProofsRule("docs/rules/style/proofs-instead-of-tests.md");

// Whether a string of the file `path` is a label of //bedrock:guarantee.
bool IsGuarantee(std::string_view path, std::string_view label) {
  return label.ends_with("//bedrock:guarantee") ||
         (path == "bedrock/BUILD.bazel" && label == ":guarantee");
}

// Whether `textual_hdrs` of the file `path` may have a file of its own package.
// That of another one has to be proved there, which one file does not tell.
bool HasOwnFile(std::string_view path, const StarlarkNode &textual_hdrs) {
  std::size_t slash = path.rfind('/');
  std::string package = absl::StrCat(
      "//", path.substr(0, slash == std::string_view::npos ? 0 : slash), ":");
  return textual_hdrs.kind != StarlarkKind::kList ||
         !absl::c_all_of(textual_hdrs.children, [&](const StarlarkNode &file) {
           return file.kind == StarlarkKind::kString &&
                  (file.text.starts_with("//") || file.text.starts_with('@')) &&
                  !absl::StrContains(file.text, package);
         });
}

// Whether the guarantees of the target that `call` of the file `path` makes are
// proved, or it can have none for others: it is a test, or a library without a
// header.
bool IsProved(std::string_view path, const StarlarkNode &file,
              const StarlarkNode &call) {
  const StarlarkNode *textual_hdrs = KeywordArgument(call, "textual_hdrs");
  return CalledName(call) == "cc_test" ||
         (CalledName(call) == "cc_library" &&
          KeywordArgument(call, "hdrs") == nullptr &&
          (textual_hdrs == nullptr || !HasOwnFile(path, *textual_hdrs))) ||
         absl::c_any_of(CallsOf(file, "guarantees_here"),
                        [&](const StarlarkNode *absl_nonnull proofs) {
                          return proofs->line > call.line;
                        });
}

}  // namespace

std::vector<Refusal> GuaranteesProved(std::string_view path,
                                      std::string_view text) {
  // It has libraries that break their guarantees on purpose, all `testonly`.
  if (path == "bedrock/proof/guarantee_example/BUILD.bazel") return {};
  // Most files do not name it, and need not parse.
  if (!absl::StrContains(text, ":guarantee")) return {};
  absl::StatusOr<StarlarkNode> file = ParseStarlark(text);
  if (!file.ok()) {
    return {Refusal(
        Phrase::About(
            path, "does not parse, so its guarantees cannot be found: ",
            file.status().ToString(absl::StatusToStringMode::kWithNoExtraData)),
        Phrase("make it valid Starlark"), kProofsRule)};
  }
  absl::flat_hash_set<const StarlarkNode *> proved;
  for (const StarlarkNode *call : NodesOfKind(*file, StarlarkKind::kCall)) {
    const StarlarkNode *deps = KeywordArgument(*call, "deps");
    if (deps == nullptr || !IsProved(path, *file, *call)) continue;
    for (const StarlarkNode *dep : NodesOfKind(*deps, StarlarkKind::kString)) {
      proved.insert(dep);
    }
  }
  std::vector<Refusal> refusals;
  for (const StarlarkNode *label : NodesOfKind(*file, StarlarkKind::kString)) {
    if (!IsGuarantee(path, label->text) || proved.contains(label)) continue;
    refusals.emplace_back(
        Phrase::About(absl::StrCat(path, ":", label->line),
                      "names //bedrock:guarantee where nothing proves what is "
                      "said with it"),
        Phrase(
            "name it in the deps of a library alone, and call "
            "guarantees_here() of //bedrock/proof:guarantees.bzl below that"),
        kProofsRule);
  }
  return refusals;
}

}  // namespace groundrules
