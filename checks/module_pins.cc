// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/module_pins.h"

#include <array>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/container/btree_map.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "checks/source_tree.h"
#include "checks/starlark.h"
#include "checks/tree_refusal.h"
#include "groundrules/refusal.h"

namespace groundrules {
namespace {

constexpr std::string_view kModuleFile = "MODULE.bazel";
constexpr Rule kRule("docs/rules/style/module-bazel-pins.md");

struct Pin {
  int line = 0;
  // Nothing for a path of this machine.
  std::string version;
};

// What the override `call` says of the version, argument by argument.
std::string VersionOf(const StarlarkNode &call) {
  // The patches are left out: a label means another file in another module.
  static constexpr auto kArguments = std::to_array<std::string_view>(
      {"branch", "commit", "integrity", "remote", "sha256", "tag", "url",
       "urls", "version"});
  std::string version;
  for (std::string_view name : kArguments) {
    const StarlarkNode *value = KeywordArgument(call, name);
    if (value == nullptr) continue;
    absl::StrAppend(&version, name, "=");
    for (const StarlarkNode *part :
         NodesOfKind(*value, StarlarkKind::kString)) {
      absl::StrAppend(&version, part->text, " ");
    }
  }
  return version;
}

// The overrides of `text`, a MODULE.bazel, by the module that each is for.
absl::btree_map<std::string, Pin> PinsOf(std::string_view text) {
  static constexpr auto kRules = std::to_array<std::string_view>(
      {"archive_override", "git_override", "local_path_override",
       "single_version_override"});
  absl::StatusOr<StarlarkNode> file = ParseStarlark(text);
  // ExplicitTestTier reports a file that does not parse.
  StarlarkNode block = file.ok() ? *std::move(file) : StarlarkNode();
  absl::btree_map<std::string, Pin> pins;
  for (std::string_view rule : kRules) {
    for (const StarlarkNode *call : CallsOf(block, rule)) {
      const StarlarkNode *module = KeywordArgument(*call, "module_name");
      if (module == nullptr) continue;
      pins[module->text] = {.line = call->line, .version = VersionOf(*call)};
    }
  }
  return pins;
}

}  // namespace

std::vector<TreeRefusal> ModulePins(const SourceTree &tree) {
  std::vector<TreeRefusal> refusals;
  absl::btree_map<std::string, Pin> ours =
      PinsOf(tree.Text(kModuleFile).value_or(""));
  for (const auto &[path, text] : FilesOf(tree, [](std::string_view path) {
         return path != kModuleFile && BaseName(path) == kModuleFile;
       })) {
    absl::btree_map<std::string, Pin> theirs = PinsOf(text);
    for (const auto &[module, pin] : ours) {
      if (pin.version.empty()) continue;
      auto their_pin = theirs.find(module);
      if (their_pin == theirs.end()) {
        refusals.push_back(
            {.path = path,
             .refusal =
                 Refusal(Phrase::About(path, "lacks the override of ", module,
                                       " that MODULE.bazel has"),
                         Phrase("copy the override of MODULE.bazel"), kRule)});
      } else if (!their_pin->second.version.empty() &&
                 their_pin->second.version != pin.version) {
        refusals.push_back(
            {.path = path,
             .refusal = Refusal(
                 Phrase::About(absl::StrCat(path, ":", their_pin->second.line),
                               "overrides ", module,
                               " with another version than MODULE.bazel does"),
                 Phrase("copy the override of MODULE.bazel"), kRule)});
      }
    }
  }
  return refusals;
}

}  // namespace groundrules
