// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/test_tiers.h"

#include <array>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/nullability.h"
#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "checks/source_tree.h"
#include "checks/starlark.h"
#include "checks/tree_refusal.h"
#include "groundrules/refusal.h"

namespace groundrules {
namespace {

constexpr Rule kTierRule("docs/rules/style/test-tiers.md");

// Whether `name` is of a macro whose test runs in a guest: one of these, or a
// project's own, by the end of its name.
bool IsGuestTest(std::string_view name) {
  static constexpr std::array<std::string_view, 5> kMacros = {
      "kernel_facts_test", "qemu_cc_test", "qemu_test", "tla_trace_test",
      "wrapped_qemu_cc_test"};
  return absl::c_contains(kMacros, name) || name.ends_with("guest_test");
}

bool IsBuildFile(std::string_view path) {
  return BaseName(path) == "BUILD" || BaseName(path) == "BUILD.bazel";
}

bool Gives(const StarlarkNode &call, std::string_view argument) {
  return KeywordArgument(call, argument) != nullptr;
}

bool GivesString(const StarlarkNode &call, std::string_view argument) {
  const StarlarkNode *value = KeywordArgument(call, argument);
  return value != nullptr && value->kind == StarlarkKind::kString;
}

// Whether what `def` declares has a tier of its own, whatever `def` is given.
bool SetsTier(const StarlarkNode &def) {
  return absl::c_any_of(
      NodesOfKind(def, StarlarkKind::kCall),
      [](const StarlarkNode *absl_nonnull call) {
        return GivesString(*call, "size") &&
               (GivesString(*call, "timeout") ||
                (IsGuestTest(CalledName(*call)) && !Gives(*call, "timeout")));
      });
}

bool TakesSize(const StarlarkNode &def) {
  auto has_parameter = [&def](auto is_wanted) {
    return absl::c_any_of(def.children, [&](const StarlarkNode &child) {
      return child.kind == StarlarkKind::kParameter && is_wanted(child.text);
    });
  };
  return has_parameter([](std::string_view name) { return name == "size"; }) ||
         (has_parameter(
              [](std::string_view name) { return name.starts_with("**"); }) &&
          !SetsTier(def));
}

using StarlarkFiles = absl::btree_map<std::string, StarlarkNode>;

// The names of the macros that take no size. One that is defined twice is not
// of them if either takes a size.
absl::btree_set<std::string> SizelessMacros(const StarlarkFiles &files) {
  // The macros of bedrock that set the size and the timeout themselves, for
  // the projects that load them.
  absl::btree_set<std::string> macros = {
      "blocking_calls_test",   "bounded_work_test", "equivalence_test",
      "exec_properties_test",  "guest_margin_test", "memory_test",
      "mutants_test",          "patch_copies_test", "property_canary_test",
      "property_mutants_test", "property_test",     "shared_memory_guest_test",
      "shared_names_test",     "style_checks_test", "verdict_test"};
  absl::btree_set<std::string> sized;
  for (const auto &[path, file] : files) {
    if (IsBuildFile(path)) continue;
    for (const StarlarkNode *def : NodesOfKind(file, StarlarkKind::kDef)) {
      (TakesSize(*def) ? sized : macros).insert(def->text);
    }
  }
  absl::btree_set<std::string> sizeless;
  absl::c_set_difference(macros, sized,
                         std::inserter(sizeless, sizeless.end()));
  return sizeless;
}

// Whether `call`, of a build file or of a .bzl file, has to give a tier.
bool DeclaresTest(const StarlarkNode &call, bool is_in_build_file,
                  const absl::btree_set<std::string> &sizeless) {
  if (Gives(call, "**")) return false;
  std::string_view name = CalledName(call);
  bool is_test = name.ends_with("_test");
  if (is_in_build_file) return is_test && !sizeless.contains(name);
  return Gives(call, "name") && (is_test || Gives(call, "size"));
}

// Refuses each test of `file` that does not give its tier.
void JudgeTests(const std::string &path, const StarlarkNode &file,
                const absl::btree_set<std::string> &sizeless,
                std::vector<TreeRefusal> &refusals) {
  bool is_build_file = IsBuildFile(path);
  for (const StarlarkNode *call : NodesOfKind(file, StarlarkKind::kCall)) {
    bool wants_timeout = !IsGuestTest(CalledName(*call));
    bool gives_tier =
        Gives(*call, "size") && Gives(*call, "timeout") == wants_timeout;
    if (gives_tier || !DeclaresTest(*call, is_build_file, sizeless)) continue;
    refusals.push_back(
        {.path = path,
         .refusal = Refusal(
             Phrase::About(absl::StrCat(path, ":", call->line), "declares a ",
                           CalledName(*call),
                           wants_timeout
                               ? " without a size and a timeout of its own"
                               : " without a size, or with a timeout, which "
                                 "its row of guest_limits.bzl gives"),
             Phrase("pick the size, and the timeout that goes with it, from "
                    "how long the test takes"),
             kTierRule)});
  }
}

}  // namespace

std::vector<TreeRefusal> ExplicitTestTier(const SourceTree &tree) {
  std::vector<TreeRefusal> refusals;
  StarlarkFiles files;
  SourceTree own = WithoutNestedModules(tree);
  for (const auto &[path, text] : FilesOf(own, [](std::string_view path) {
         return IsBuildFile(path) || path.ends_with(".bzl");
       })) {
    absl::StatusOr<StarlarkNode> file = ParseStarlark(text);
    if (file.ok()) {
      files.emplace(path, *std::move(file));
      continue;
    }
    refusals.push_back(
        {.path = path,
         .refusal =
             Refusal(Phrase::About(
                         path, "does not parse, so its tests cannot be read: ",
                         file.status().ToString(
                             absl::StatusToStringMode::kWithNoExtraData)),
                     Phrase("make it valid Starlark"), kTierRule)});
  }
  absl::btree_set<std::string> sizeless = SizelessMacros(files);
  for (const auto &[path, file] : files) {
    JudgeTests(path, file, sizeless, refusals);
  }
  return refusals;
}

}  // namespace groundrules
