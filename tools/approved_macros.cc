// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/approved_macros.h"

#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/base/no_destructor.h"
#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/strings/str_split.h"
#include "bedrock/status.h"
#include "re2/re2.h"

namespace dcfs {
namespace {

constexpr std::string_view kAllowed =
    "cppcoreguidelines-macro-usage.AllowedRegexp";
constexpr std::string_view kIgnored =
    "readability-identifier-naming.MacroDefinitionIgnoredRegexp";
// Exempt in general. That a macro of this shape is a guard is for clang to say
// (tools/tidy_plugin).
constexpr std::string_view kGuards = "[A-Z][A-Z0-9_]*_H_";

}  // namespace

absl::StatusOr<std::vector<ApprovedMacro>> ParseApprovedMacros(
    std::string_view text) {
  static const absl::NoDestructor<RE2> kLine(
      R"(([A-Za-z_]\w*)\|(prefixed|exempt|third_party)\|\d{4}-\d\d-\d\d\|([^|]*)\|.*\S.*)");
  std::vector<ApprovedMacro> macros;
  absl::btree_set<std::string> names;
  for (std::string_view line : absl::StrSplit(text, '\n')) {
    if (line.starts_with('#') || absl::StripAsciiWhitespace(line).empty()) {
      continue;
    }
    ApprovedMacro macro;
    std::string_view kind;
    if (!RE2::FullMatch(line, *kLine, &macro.name, &kind, &macro.allowance)) {
      return InvalidArgumentErrorBuilder()
             << "not name|prefixed, exempt or third_party|date|allowance|"
                "russ's words: "
             << line;
    }
    if (kind == "prefixed" && !macro.name.starts_with("DCFS_")) {
      return InvalidArgumentErrorBuilder()
             << macro.name << " is marked prefixed and does not start with "
             << "DCFS_";
    }
    if (kind == "exempt") macro.kind = MacroKind::kExempt;
    if (kind == "third_party") macro.kind = MacroKind::kThirdParty;
    if (!names.insert(macro.name).second) {
      return InvalidArgumentErrorBuilder() << macro.name << " is listed twice";
    }
    macros.push_back(macro);
  }
  return macros;
}

absl::btree_map<std::string, std::string> MacroOptions(
    std::span<const ApprovedMacro> macros) {
  absl::btree_set<std::string_view> ignored = {kGuards};
  for (const ApprovedMacro &macro : macros) {
    if (macro.kind != MacroKind::kPrefixed) ignored.insert(macro.name);
  }
  return {{std::string(kAllowed), "'^$'"},
          {std::string(kIgnored),
           absl::StrCat("'^(", absl::StrJoin(ignored, "|"), ")$'")}};
}

std::vector<std::string> ConfigProblems(std::span<const ApprovedMacro> macros,
                                        std::string_view config) {
  std::vector<std::string> problems;
  absl::btree_set<std::string_view> lines;
  for (std::string_view line : absl::StrSplit(config, '\n')) {
    lines.insert(absl::StripAsciiWhitespace(line));
  }
  for (const auto &[key, value] : MacroOptions(macros)) {
    if (lines.contains(absl::StrCat(key, ": ", value))) continue;
    problems.push_back(absl::StrCat(
        ".clang-tidy: ", key, " is not ", value,
        ", which tools/approved_macros.txt gives; fix: run `bazel run "
        "//tools:approved_macros -- --write`"));
  }
  return problems;
}

std::string WithMacroOptions(std::span<const ApprovedMacro> macros,
                             std::string_view config) {
  std::vector<std::string> lines = absl::StrSplit(config, '\n');
  for (const auto &[key, value] : MacroOptions(macros)) {
    std::string start = absl::StrCat("  ", key, ": ");
    for (std::string &line : lines) {
      if (line.starts_with(start)) line = absl::StrCat(start, value);
    }
  }
  return absl::StrJoin(lines, "\n");
}

}  // namespace dcfs
