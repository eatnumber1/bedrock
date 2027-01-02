// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/warning_checks.h"

#include <cstddef>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/no_destructor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "checks/source_tree.h"
#include "checks/table_rows.h"
#include "checks/tree_refusal.h"
#include "groundrules/refusal.h"
#include "re2/re2.h"

namespace groundrules {
namespace {

constexpr Literal kSuppressions = "tools/warning_suppressions.txt";
constexpr Rule kSuppressionRule("docs/rules/style/suppress-narrowly.md");

bool IsBuildFile(std::string_view path) {
  return BaseName(path).starts_with("BUILD") || path.ends_with(".bazelrc") ||
         path.ends_with(".bzl");
}

// Whether `path` is the copy of bedrock's flags that a test of the project
// compares (groundrules/shared_files.bzl). bedrock has the rows for it.
bool IsCopyOfBedrocks(const SourceTree &tree, std::string_view path) {
  return path == "bedrock.bazelrc" &&
         absl::StrContains(tree.Text("BUILD.bazel").value_or(""),
                           "\nshared_files(") &&
         !tree.IsFile("groundrules/shared/bedrock.bazelrc");
}

// The suppressions on `line` of a build file.
std::vector<std::string> SuppressedFlags(std::string_view line) {
  // The repository of a module, `name+/`, or one of an http_archive, `+name/`.
  static const absl::NoDestructor<RE2> kOfOthers(
      R"(--per_file_copt=(?:[\w-]+\[\+\]|\[\+\][\w-]+)/@)");
  static const absl::NoDestructor<RE2> kFlag(
      R"((?:^|[^\w-])(-w)(?:[^\w-]|$)|(-Wno-[\w+-]+))");
  std::vector<std::string> flags;
  line = line.substr(0, line.find(" #"));
  if (absl::StripLeadingAsciiWhitespace(line).starts_with('#') ||
      RE2::PartialMatch(line, *kOfOthers)) {
    return flags;
  }
  std::string_view all;
  std::string_view one;
  while (RE2::FindAndConsume(&line, *kFlag, &all, &one)) {
    flags.emplace_back(all.empty() ? one : all);
  }
  return flags;
}

// `#pragma` or _Pragma of a diagnostic, or one that makes the file a system
// header.
bool IsSuppressingPragma(std::string_view line) {
  static const absl::NoDestructor<RE2> kPragma(
      R"re(^\s*#\s*pragma\s+(?:clang|GCC)\s+(?:diagnostic|system_header)\b)re"
      R"re(|^[^"]*\b_Pragma\s*\(\s*"(?:clang|GCC)\s+)re"
      R"re((?:diagnostic|system_header)\b)re");
  line = absl::StripAsciiWhitespace(line);
  return !line.starts_with("//") && RE2::PartialMatch(line, *kPragma);
}

std::vector<std::string> SuppressionsOn(std::string_view path,
                                        std::string_view line) {
  if (IsBuildFile(path)) return SuppressedFlags(line);
  if (!IsSuppressingPragma(line)) return {};
  return {std::string(absl::StripAsciiWhitespace(line))};
}

// A row of tools/warning_suppressions.txt.
struct ApprovedSuppression {
  std::string path;
  std::string what;   // the flag, or the whole pragma
  std::string scope;  // what it is a suppression for
  bool used = false;
};

std::vector<ApprovedSuppression> ReadSuppressions(
    const SourceTree &tree, std::vector<TreeRefusal> &refusals) {
  // FILE | WHAT | SCOPE | REASON, as the header of the list says.
  constexpr size_t kFields = 4;
  std::vector<ApprovedSuppression> approved;
  for (const std::vector<std::string> &row :
       TableRows(tree, kSuppressions.view())) {
    if (row.size() != kFields || absl::c_linear_search(row, "")) {
      refusals.push_back(
          {.path = std::string(kSuppressions.view()),
           .refusal = Refusal(
               Phrase::About(kSuppressions.view(),
                             "has a row without its four fields: ", row[0]),
               Phrase("write the row as `path | flag or pragma | "
                      "scope | reason`"),
               kSuppressionRule)});
      continue;
    }
    approved.push_back({.path = row[0], .what = row[1], .scope = row[2]});
  }
  return approved;
}

// Whether `what`, a suppression in `path`, has a row that no other has used. It
// uses the row.
bool IsApproved(std::vector<ApprovedSuppression> &approved,
                std::string_view path, std::string_view what) {
  auto row = absl::c_find_if(
      approved, [path, what](const ApprovedSuppression &candidate) {
        return !candidate.used && candidate.path == path &&
               candidate.what == what;
      });
  if (row == approved.end()) return false;
  row->used = true;
  return true;
}

// The rows of `approved` that no line has used.
std::vector<TreeRefusal> UnusedRows(
    const std::vector<ApprovedSuppression> &approved) {
  std::vector<TreeRefusal> refusals;
  for (const ApprovedSuppression &row : approved) {
    if (row.used) continue;
    refusals.push_back(
        {.path = std::string(kSuppressions.view()),
         .refusal = Refusal(Phrase::About(kSuppressions.view(), "has `",
                                          row.what, "` (", row.scope, ") for ",
                                          row.path, ", where no line has it"),
                            Phrase("delete the row"), kSuppressionRule)});
  }
  return refusals;
}

}  // namespace

std::vector<TreeRefusal> WarningSuppressions(const SourceTree &tree) {
  std::vector<TreeRefusal> refusals;
  std::vector<ApprovedSuppression> approved = ReadSuppressions(tree, refusals);
  for (const SourceFile &file : FilesOf(tree, [&tree](std::string_view path) {
         if (IsBuildFile(path)) {
           return !IsCopyOfBedrocks(tree, path) &&
                  !path.starts_with("third_party/");
         }
         return IsCxxFile(path) || path.ends_with(".c");
       })) {
    int number = 0;
    for (std::string_view line : TextLines(file.text)) {
      ++number;
      for (const std::string &what : SuppressionsOn(file.path, line)) {
        if (IsApproved(approved, file.path, what)) continue;
        refusals.push_back(
            {.path = file.path,
             .refusal = Refusal(
                 Phrase::About(absl::StrCat(file.path, ":", number),
                               "silences a warning in our code (", what, ")"),
                 Phrase("fix the warning; if it cannot be fixed, add a row "
                        "with the scope and the reason to ",
                        kSuppressions.view(),
                        ", at the narrowest scope (one target, one file, a "
                        "few lines)"),
                 kSuppressionRule)});
      }
    }
  }
  absl::c_move(UnusedRows(approved), std::back_inserter(refusals));
  return refusals;
}

}  // namespace groundrules
