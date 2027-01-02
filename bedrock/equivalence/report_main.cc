// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// Judges a report of equivalence_main, or of mutants_main (equivalence.bzl):
//   same REPORT                   it is proven, and takes nothing for granted
//   property REPORT FILE          it is proven, and its pairs are FILE's lines
//                                 but `#` ones, of which one makes it a list
//                                 that no commit may grow without saying so
//   list REPORT [FILE]            FILE has what is not proven, if any
//   mutants REPORT NAME...        the changes NAME, no others, are not found
//   disproved REPORT CLAIM CHECK  CLAIM alone fails, in a case of the solver,
//                                 by CHECK, a part of what is said of it
//   all_disproved REPORT CHECK    so does each claim, and there is one
#include <cstddef>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/nullability.h"
#include "absl/container/btree_map.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/span_of.h"
#include "bedrock/testonly/files.h"

namespace {

// source: the line below that says how to call it.
constexpr size_t kKind = 1;
// source: the same line.
constexpr size_t kReport = 2;
// source: the same line.
constexpr size_t kNames = 3;
constexpr std::string_view kNotFound = "not found: ";
constexpr std::string_view kNotProven = "not proven ";
constexpr std::string_view kSame = "same ";
// source: grows/grows.h: each line of the file is a row that is owed for.
constexpr std::string_view kShrinkOnly = "# shrink-only: lines";
// What makes grows_tool ask for russ's word for each line that a commit adds.
constexpr std::string_view kShrinks = "# shrink-only: lines approval=russ\n";
// What check.cc writes behind a failure that it knows no case of.
constexpr std::string_view kNoAnswer = "(the solver has no answer)";

// The pairs of `report`, if each thing that it assumes stands behind one. Says
// which does not.
std::optional<std::vector<std::string_view>> PairsOf(std::string_view report) {
  std::vector<std::string_view> pairs;
  bool has_pair = false;
  bool has_all = true;
  for (std::string_view line : absl::StrSplit(report, '\n')) {
    if (absl::ConsumePrefix(&line, "pair: ")) {
      pairs.push_back(line);
      has_pair = true;
    } else if (!absl::ConsumePrefix(&line, "assumed: ") &&
               !absl::ConsumePrefix(&line, "owed: ")) {
      has_pair = false;
    } else if (!has_pair) {
      absl::PrintF("assumed without a pair: %s\n", line);
      has_all = false;
    }
  }
  if (!has_all) return std::nullopt;
  return pairs;
}

// Whether `file` has a line for each of `left` and no other. Says which are not
// so, and `why` one should not be there.
bool IsLeft(std::vector<std::string_view> left, std::string_view file,
            std::string_view why) {
  std::vector<std::string_view> listed;
  for (std::string_view line : absl::StrSplit(file, '\n')) {
    if (!line.empty() && !line.starts_with('#')) listed.push_back(line);
  }
  absl::c_sort(left);
  absl::c_sort(listed);
  std::vector<std::string_view> added;
  absl::c_set_difference(left, listed, std::back_inserter(added));
  for (std::string_view line : added) {
    absl::PrintF("not in the file: %s\n", line);
  }
  std::vector<std::string_view> stale;
  absl::c_set_difference(listed, left, std::back_inserter(stale));
  for (std::string_view line : stale) {
    absl::PrintF("%s, delete it from the file: %s\n", why, line);
  }
  return added.empty() && stale.empty();
}

// Whether `file` is such a list. Says so if it is not: a proof of a caller
// rests on what is in it, and names this proof alone.
bool IsShrinkOnly(std::string_view file) {
  std::vector<std::string_view> lines = absl::StrSplit(file, '\n');
  if (absl::c_linear_search(lines, kShrinkOnly)) return true;
  absl::PrintF("the file has no line: %s\n", kShrinkOnly);
  return false;
}

// Whether `report` says that it is proven, and `file` has its pairs.
bool IsProperty(std::string_view report, std::string_view file) {
  if (!report.starts_with("same\n")) return false;
  std::optional<std::vector<std::string_view>> pairs = PairsOf(report);
  if (!pairs.has_value()) return false;
  return IsLeft(*std::move(pairs), file, "no longer assumed");
}

// Whether `file` has the functions that `list` says are not proven. It is empty
// if there is none.
bool IsList(std::string_view list, std::string_view file) {
  if (!file.empty() && !file.starts_with(kShrinks)) {
    absl::PrintF("the file has to begin with: %s", kShrinks);
    return false;
  }
  std::vector<std::string_view> left;
  for (std::string_view line : absl::StrSplit(list, '\n', absl::SkipEmpty())) {
    if (line.starts_with("  ") || line.starts_with("proven ") ||
        line.starts_with("guarantee ")) {
      continue;
    }
    if (!absl::ConsumePrefix(&line, "assumes ") &&
        !absl::ConsumePrefix(&line, "in part ") &&
        !absl::ConsumePrefix(&line, "owed ")) {
      absl::PrintF("not a line of a list: %s\n", line);
      return false;
    }
    left.push_back(line);
  }
  return IsLeft(std::move(left), file, "proven or gone");
}

// Whether the lines name just what `expected` has, and one change was found.
bool IsExpected(std::string_view report,
                std::vector<std::string_view> expected) {
  std::vector<std::string_view> found;
  for (std::string_view line : absl::StrSplit(report, '\n')) {
    if (line.starts_with(kNotFound)) {
      found.push_back(line.substr(kNotFound.size()));
    }
  }
  absl::c_sort(found);
  absl::c_sort(expected);
  return found == expected && report.starts_with("found ") &&
         !report.starts_with("found 0 ");
}

// Whether `claim` alone is not proven, and because of `check`, with an answer
// of the solver: that it came to a limit is no disproof. What the prover does
// not follow has another text than `check`.
bool IsDisproved(std::string_view report, std::string_view claim,
                 std::string_view check) {
  std::string head = absl::StrCat(kNotProven, claim, ":");
  std::string place = absl::StrCat("  ", claim, "/");
  bool has_case = false;
  for (std::string_view line : absl::StrSplit(report, '\n')) {
    if (line.starts_with(kNotProven) && !line.starts_with(head)) return false;
    has_case |= line.starts_with(place) && !line.ends_with(kNoAnswer) &&
                absl::StrContains(line, check);
  }
  return has_case && report.starts_with("not proven\n");
}

// Whether every claim of `report` is not proven, as IsDisproved has it of one.
// Says which are not so. A claim that is split into cases has a line of its
// name for each, and fails if it does in one.
bool AreAllDisproved(std::string_view report, std::string_view check) {
  absl::btree_map<std::string_view, bool> has_case;
  std::string_view claim;
  for (std::string_view line : absl::StrSplit(report, '\n')) {
    std::string_view rest = line;
    if (absl::ConsumePrefix(&rest, kNotProven) ||
        absl::ConsumePrefix(&rest, kSame)) {
      claim = rest.substr(0, rest.find(':'));
      has_case.try_emplace(claim, false);
    } else if (line.starts_with(absl::StrCat("  ", claim, "/")) &&
               !line.ends_with(kNoAnswer) && absl::StrContains(line, check)) {
      has_case[claim] = true;
    }
  }
  bool are_all = true;
  for (const auto &[name, has] : has_case) {
    if (!has) absl::PrintF("no case against %s\n", name);
    are_all &= has;
  }
  return are_all && !has_case.empty() && report.starts_with("not proven\n");
}

// Whether the report is as `kind` and `names` say, or none if they say nothing.
std::optional<bool> IsRight(std::string_view kind, std::string_view report,
                            std::vector<std::string_view> names) {
  // No file is there for what it would assume.
  if (kind == "same") return names.empty() && IsProperty(report, "");
  if (kind == "mutants") return IsExpected(report, std::move(names));
  if (kind == "disproved" && names.size() == 2) {
    return IsDisproved(report, names[0], names[1]);
  }
  if (kind == "all_disproved" && names.size() == 1) {
    return AreAllDisproved(report, names[0]);
  }
  return std::nullopt;
}

}  // namespace

int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> arguments =
      bedrock::SpanOf(argv, static_cast<size_t>(argc));
  constexpr std::string_view kUsage =
      "usage: report_main same|property|list|mutants|disproved|all_disproved "
      "REPORT [NAME...]\n";
  if (arguments.size() < kNames) {
    absl::PrintF("%s", kUsage);
    return 1;
  }
  absl::StatusOr<std::string> report =
      bedrock::ReadFileToString(arguments[kReport]);
  if (!report.ok()) {
    absl::PrintF("%s\n", report.status().ToString());
    return 1;
  }
  absl::PrintF("%s", *report);
  std::span<char *absl_nonnull> names = arguments.subspan(kNames);
  std::optional<bool> is_right;
  std::string_view kind = arguments[kKind];
  if (kind == "list" && names.empty()) {
    is_right = IsList(*report, "");
  } else if ((kind == "property" || kind == "list") && names.size() == 1) {
    absl::StatusOr<std::string> file = bedrock::ReadFileToString(names[0]);
    if (!file.ok()) {
      absl::PrintF("%s\n", file.status().ToString());
      return 1;
    }
    is_right = kind == "list"
                   ? IsList(*report, *file)
                   : IsShrinkOnly(*file) && IsProperty(*report, *file);
  } else {
    is_right = IsRight(kind, *report, {names.begin(), names.end()});
  }
  if (!is_right.has_value()) {
    absl::PrintF("%s", kUsage);
    return 1;
  }
  if (!*is_right) absl::PrintF("This is not as the test says.\n");
  return *is_right ? 0 : 1;
}
