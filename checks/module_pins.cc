// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/module_pins.h"

#include <array>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/container/btree_map.h"
#include "absl/status/status.h"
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

// The overrides of `file`, a MODULE.bazel, by the module that each is for.
absl::btree_map<std::string, Pin> PinsOf(const StarlarkNode &file) {
  static constexpr auto kRules = std::to_array<std::string_view>(
      {"archive_override", "git_override", "local_path_override",
       "single_version_override"});
  absl::btree_map<std::string, Pin> pins;
  for (std::string_view rule : kRules) {
    for (const StarlarkNode *call : CallsOf(file, rule)) {
      const StarlarkNode *module = KeywordArgument(*call, "module_name");
      if (module == nullptr) continue;
      pins[module->text] = {.line = call->line, .version = VersionOf(*call)};
    }
  }
  return pins;
}

// The name that `file`, a MODULE.bazel, gives its module.
std::string NameOf(const StarlarkNode &file) {
  for (const StarlarkNode *call : CallsOf(file, "module")) {
    const StarlarkNode *name = KeywordArgument(*call, "name");
    if (name != nullptr) return name->text;
  }
  return "";
}

// That the pins at `path` were not read, because of `status`.
TreeRefusal Unread(std::string_view path, const absl::Status &status) {
  return {.path = std::string(path),
          .refusal =
              Refusal(Phrase::About(path,
                                    "does not parse, so its overrides are not "
                                    "compared: ",
                                    status),
                      Phrase("mend the file"), kRule)};
}

// What the root's MODULE.bazel says of overrides.
struct Root {
  std::string name;
  absl::btree_map<std::string, Pin> pins;
};

// The pins of `root` that `theirs`, those at `path`, lack or have in another
// version.
std::vector<TreeRefusal> MissingOrOther(
    std::string_view path, const absl::btree_map<std::string, Pin> &theirs,
    const Root &root) {
  std::vector<TreeRefusal> refusals;
  for (const auto &[module, pin] : root.pins) {
    if (pin.version.empty()) continue;
    auto their_pin = theirs.find(module);
    if (their_pin == theirs.end()) {
      refusals.push_back(
          {.path = std::string(path),
           .refusal =
               Refusal(Phrase::About(path, "lacks the override of ", module,
                                     " that MODULE.bazel has"),
                       Phrase("copy the override of MODULE.bazel"), kRule)});
    } else if (!their_pin->second.version.empty() &&
               their_pin->second.version != pin.version) {
      refusals.push_back(
          {.path = std::string(path),
           .refusal = Refusal(
               Phrase::About(absl::StrCat(path, ":", their_pin->second.line),
                             "overrides ", module,
                             " with another version than MODULE.bazel does"),
               Phrase("copy the override of MODULE.bazel"), kRule)});
    }
  }
  return refusals;
}

// The pins of `theirs`, those at `path`, that `root` does not have.
std::vector<TreeRefusal> OnlyTheirs(
    std::string_view path, const absl::btree_map<std::string, Pin> &theirs,
    const Root &root) {
  std::vector<TreeRefusal> refusals;
  for (const auto &[module, pin] : theirs) {
    if (pin.version.empty() || module == root.name ||
        root.pins.contains(module)) {
      continue;
    }
    refusals.push_back(
        {.path = std::string(path),
         .refusal = Refusal(
             Phrase::About(absl::StrCat(path, ":", pin.line), "overrides ",
                           module, ", which MODULE.bazel does not"),
             Phrase("delete the override, or add it to MODULE.bazel"), kRule)});
  }
  return refusals;
}

}  // namespace

std::vector<TreeRefusal> ModulePins(const SourceTree &tree) {
  absl::StatusOr<StarlarkNode> file =
      ParseStarlark(tree.Text(kModuleFile).value_or(""));
  if (!file.ok()) return {Unread(kModuleFile, file.status())};
  Root root = {.name = NameOf(*file), .pins = PinsOf(*file)};
  std::vector<TreeRefusal> refusals;
  for (const auto &[path, text] : FilesOf(tree, [](std::string_view path) {
         return path != kModuleFile && BaseName(path) == kModuleFile;
       })) {
    absl::StatusOr<StarlarkNode> nested = ParseStarlark(text);
    if (!nested.ok()) {
      refusals.push_back(Unread(path, nested.status()));
      continue;
    }
    absl::btree_map<std::string, Pin> theirs = PinsOf(*nested);
    absl::c_move(MissingOrOther(path, theirs, root),
                 std::back_inserter(refusals));
    absl::c_move(OnlyTheirs(path, theirs, root), std::back_inserter(refusals));
  }
  return refusals;
}

}  // namespace groundrules
