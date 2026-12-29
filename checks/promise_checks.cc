// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/promise_checks.h"

#include <string_view>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/nullability.h"
#include "absl/container/flat_hash_set.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "checks/starlark.h"
#include "groundrules/refusal.h"

namespace groundrules {
namespace {

constexpr Rule kProofsRule("docs/rules/style/proofs-instead-of-tests.md");

// Whether a string of the file `path` is a label of //bedrock:promise.
bool IsPromise(std::string_view path, std::string_view label) {
  return label.ends_with("//bedrock:promise") ||
         (path == "bedrock/BUILD.bazel" && label == ":promise");
}

// Whether the promises of the target that `call` makes are proved, or it can
// have none for others: it is a test, or a library without a header.
bool IsProved(const StarlarkNode &file, const StarlarkNode &call) {
  return CalledName(call) == "cc_test" ||
         (CalledName(call) == "cc_library" &&
          KeywordArgument(call, "hdrs") == nullptr) ||
         absl::c_any_of(CallsOf(file, "promises_here"),
                        [&](const StarlarkNode *absl_nonnull proofs) {
                          return proofs->line > call.line;
                        });
}

}  // namespace

std::vector<Refusal> PromisesProved(std::string_view path,
                                    std::string_view text) {
  // It has libraries that break their promises on purpose, all `testonly`.
  if (path == "bedrock/proof/promise_example/BUILD.bazel") return {};
  // Most files do not name it, and need not parse.
  if (!absl::StrContains(text, ":promise")) return {};
  absl::StatusOr<StarlarkNode> file = ParseStarlark(text);
  if (!file.ok()) {
    return {Refusal(
        Phrase::About(
            path, "does not parse, so its promises cannot be found: ",
            file.status().ToString(absl::StatusToStringMode::kWithNoExtraData)),
        Phrase("make it valid Starlark"), kProofsRule)};
  }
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
    if (!IsPromise(path, label->text) || proved.contains(label)) continue;
    refusals.emplace_back(
        Phrase::About(absl::StrCat(path, ":", label->line),
                      "names //bedrock:promise where nothing proves what is "
                      "promised with it"),
        Phrase("name it in the deps of a library alone, and call "
               "promises_here() of //bedrock/proof:promises.bzl below that"),
        kProofsRule);
  }
  return refusals;
}

}  // namespace groundrules
