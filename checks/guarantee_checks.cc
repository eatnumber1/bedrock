// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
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

// Whether the guarantees of the target that `call` makes are proved, or it can
// have none for others: it is a test, or a library without a header.
bool IsProved(const StarlarkNode &file, const StarlarkNode &call) {
  return CalledName(call) == "cc_test" ||
         (CalledName(call) == "cc_library" &&
          KeywordArgument(call, "hdrs") == nullptr) ||
         absl::c_any_of(CallsOf(file, "guarantees_here"),
                        [&](const StarlarkNode *absl_nonnull proofs) {
                          return proofs->line > call.line;
                        });
}

// Whether `file` has a library that is not `testonly`.
bool HasProduct(const StarlarkNode &file) {
  return absl::c_none_of(CallsOf(file, "package"),
                         [](const StarlarkNode *absl_nonnull package) {
                           return KeywordArgument(
                                      *package, "default_testonly") != nullptr;
                         }) &&
         absl::c_any_of(CallsOf(file, "cc_library"),
                        [](const StarlarkNode *absl_nonnull library) {
                          return KeywordArgument(*library, "testonly") ==
                                 nullptr;
                        });
}

Refusal DoesNotParse(std::string_view path, const absl::Status &why) {
  return {
      Phrase::About(path, "does not parse, so its guarantees cannot be found: ",
                    why.ToString(absl::StatusToStringMode::kWithNoExtraData)),
      Phrase("make it valid Starlark"), kProofsRule};
}

}  // namespace

std::vector<Refusal> GuaranteesProved(std::string_view path,
                                      std::string_view text) {
  // It has libraries that break their guarantees on purpose, all `testonly`.
  if (path == "bedrock/proof/guarantee_example/BUILD.bazel") return {};
  // Most files do not name it, and need not parse.
  if (!absl::StrContains(text, ":guarantee")) return {};
  absl::StatusOr<StarlarkNode> file = ParseStarlark(text);
  if (!file.ok()) return {DoesNotParse(path, file.status())};
  absl::flat_hash_set<const StarlarkNode *> proved;
  for (const StarlarkNode *call : NodesOfKind(*file, StarlarkKind::kCall)) {
    const StarlarkNode *deps = KeywordArgument(*call, "deps");
    if (deps == nullptr || !IsProved(*file, *call)) continue;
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

std::vector<Refusal> ProofListsLast(std::string_view path,
                                    std::string_view text) {
  // Most files have no library, and need not parse.
  if (!path.starts_with("bedrock/") || !path.ends_with("BUILD.bazel") ||
      !absl::StrContains(text, "cc_library")) {
    return {};
  }
  absl::StatusOr<StarlarkNode> file = ParseStarlark(text);
  if (!file.ok()) return {DoesNotParse(path, file.status())};
  if (!HasProduct(*file)) return {};
  const StarlarkNode &last = file->children.back();
  if (last.kind == StarlarkKind::kCall &&
      CalledName(last) == "proof_list_here") {
    return {};
  }
  return {Refusal(
      Phrase::About(path,
                    "does not end with proof_list_here(), so nothing "
                    "asks for a proof of what its libraries do"),
      Phrase("end it with proof_list_here() of //bedrock/proof:proof_list.bzl, "
             "below style_findings_here()"),
      kProofsRule)};
}

}  // namespace groundrules
