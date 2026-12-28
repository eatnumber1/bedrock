// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/coverage/coverage_floor.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/status.h"

namespace bedrock {
namespace {

// Hundredths of a percent, as printed and compared.
struct Percentages {
  int64_t lines = 0;
  int64_t branches = 0;
};

struct Floor {
  absl::btree_map<std::string, Percentages> directories;
  absl::btree_set<std::string> unmeasured;
  absl::btree_set<std::string> racy;
};

constexpr int64_t kHundredths = 100;
constexpr double kAll = 100;
constexpr int64_t kWhole = int64_t{100} * kHundredths;

absl::StatusOr<int64_t> ParsePercentage(std::string_view text) {
  double value = 0;
  if (!absl::SimpleAtod(text, &value) || std::isnan(value) || value < 0 ||
      value > kAll) {
    return InvalidArgumentErrorBuilder()
           << "the floor has '" << text << "', which is no percentage";
  }
  return std::llround(value * static_cast<double>(kHundredths));
}

absl::StatusOr<Floor> ParseFloor(std::string_view text) {
  Floor floor;
  for (std::string_view line : absl::StrSplit(text, '\n')) {
    std::vector<std::string_view> words =
        absl::StrSplit(line.substr(0, line.find('#')), ' ', absl::SkipEmpty());
    if (words.empty()) continue;
    if (words[0] == "unmeasured" && words.size() == 2) {
      floor.unmeasured.emplace(words[1]);
      continue;
    }
    if (words[0] == "racy" && words.size() == 2) {
      floor.racy.emplace(words[1]);
      continue;
    }
    constexpr size_t kLines = 2;
    constexpr size_t kBranches = 4;
    if (words.size() != kBranches + 1 || !absl::EndsWith(words[0], "/") ||
        words[kLines - 1] != "lines" || words[kBranches - 1] != "branches") {
      return InvalidArgumentErrorBuilder()
             << "the floor has the line '" << line
             << "', which is none of DIRECTORY/ lines X branches Y, "
                "unmeasured FILE and racy FILE";
    }
    Percentages percentages;
    ASSIGN_OR_RETURN(percentages.lines, ParsePercentage(words[kLines]));
    ASSIGN_OR_RETURN(percentages.branches, ParsePercentage(words[kBranches]));
    if (!floor.directories.emplace(words[0], percentages).second) {
      return InvalidArgumentErrorBuilder()
             << "the floor has " << words[0] << " twice";
    }
  }
  return floor;
}

struct Totals {
  int64_t lines_run = 0;
  int64_t lines = 0;
  int64_t branches_run = 0;
  int64_t branches = 0;
};

struct Report {
  absl::btree_map<std::string, Totals> files;
  std::string impossible_counts;
};

// What the record of one file says of lines whose count is suspect. Its lines
// may come after its branches.
struct Record {
  absl::btree_map<std::string, int64_t> line_counts;
  std::vector<std::pair<std::string, int64_t>> large_branches;
};

// The sum of the counts of several tests, `count`, without the 2^32 that each
// count below zero added.
int64_t WithoutWraps(int64_t count) {
  // Measured 2026-12-28 in refold's reports: each such count of one test was
  // 2^32 less a few thousand to 540 million.
  constexpr int64_t kWrap = int64_t{1} << 32;
  int64_t rest = count % kWrap;
  return rest < kWrap / 2 ? rest : rest - kWrap;
}

// A count that went below zero is near a multiple of 2^32. A branch may truly
// run that often, but no more often than its line.
void JudgeLargeBranches(std::string_view file, const Record &record,
                        const absl::btree_set<std::string> &racy,
                        Report &report) {
  for (const auto &[line, count] : record.large_branches) {
    auto found = record.line_counts.find(line);
    if (found != record.line_counts.end() && count <= found->second) continue;
    if (absl::c_any_of(racy, [&](std::string_view name) {
          return NameStandsFor(name, file);
        })) {
      if (WithoutWraps(count) <= 0) --report.files[file].branches_run;
      continue;
    }
    absl::StrAppendFormat(
        &report.impossible_counts,
        "FAIL: %s:%s has a branch that ran %d times, which is no count: "
        "measure again\n",
        file, line, count);
  }
}

absl::StatusOr<int64_t> ParseCount(std::string_view text,
                                   std::string_view line) {
  int64_t count = 0;
  if (!absl::SimpleAtoi(text, &count) || count < 0) {
    return InvalidArgumentErrorBuilder()
           << "the report has the line '" << line << "', whose count is none";
  }
  return count;
}

// Counts `line` of the record of `file`: DA:LINE,COUNT is a line, and
// BRDA:LINE,BLOCK,BRANCH,COUNT a branch, whose count is `-` where its line did
// not run.
absl::Status ReadLine(std::string_view line, std::string_view file,
                      Record &record, Report &report) {
  std::string_view fields = line;
  bool is_branch = absl::ConsumePrefix(&fields, "BRDA:");
  if (!is_branch && !absl::ConsumePrefix(&fields, "DA:")) {
    return absl::OkStatus();
  }
  std::vector<std::string_view> values = absl::StrSplit(fields, ',');
  constexpr size_t kLineCount = 1;
  constexpr size_t kBranchCount = 3;
  size_t count_at = is_branch ? kBranchCount : kLineCount;
  if (file.empty() || values.size() <= count_at) {
    return InvalidArgumentErrorBuilder()
           << "the report has the line '" << line << "' out of place";
  }
  Totals &totals = report.files[file];
  int64_t &all = is_branch ? totals.branches : totals.lines;
  int64_t &run = is_branch ? totals.branches_run : totals.lines_run;
  ++all;
  if (is_branch && values[count_at] == "-") return absl::OkStatus();
  ASSIGN_OR_RETURN(int64_t count, ParseCount(values[count_at], line));
  if (count > 0) ++run;
  constexpr int64_t kFirstLarge = int64_t{3} << 30;
  if (!is_branch) {
    record.line_counts[values[0]] = count;
  } else if (count >= kFirstLarge) {
    record.large_branches.emplace_back(values[0], count);
  }
  return absl::OkStatus();
}

absl::StatusOr<Report> ReadReport(std::string_view lcov,
                                  const absl::btree_set<std::string> &racy) {
  Report report;
  Record record;
  std::string_view file;
  for (std::string_view line : absl::StrSplit(lcov, '\n')) {
    std::string_view source = line;
    if (absl::ConsumePrefix(&source, "SF:")) {
      file = source;
    } else if (line == "end_of_record") {
      JudgeLargeBranches(file, record, racy, report);
      record = Record();
      file = "";
    } else {
      RETURN_IF_ERROR(ReadLine(line, file, record, report));
    }
  }
  if (!file.empty()) {
    return InvalidArgumentErrorBuilder()
           << "the report ends within the record of " << file;
  }
  return report;
}

bool Counts(std::string_view file, std::string_view directory) {
  return absl::StartsWith(file, directory) &&
         (absl::EndsWith(file, ".cc") || absl::EndsWith(file, ".h")) &&
         !absl::EndsWith(file, "_test.cc") &&
         !absl::StrContains(file, "/testonly/");
}

Totals TotalsBelow(std::string_view directory, const Report &report) {
  Totals sum;
  for (const auto &[file, totals] : report.files) {
    if (!Counts(file, directory)) continue;
    sum.lines_run += totals.lines_run;
    sum.lines += totals.lines;
    sum.branches_run += totals.branches_run;
    sum.branches += totals.branches;
  }
  return sum;
}

// Rounded down, so that 100.00 is every one of them.
int64_t PercentageOf(int64_t run, int64_t all) {
  return all == 0 ? kWhole : run * kWhole / all;
}

std::string Shown(int64_t hundredths) {
  return absl::StrFormat("%d.%02d", hundredths / kHundredths,
                         hundredths % kHundredths);
}

std::string Shown(const Percentages &percentages) {
  return absl::StrFormat("lines %s branches %s", Shown(percentages.lines),
                         Shown(percentages.branches));
}

bool IsBelow(const Percentages &left, const Percentages &right) {
  return left.lines < right.lines || left.branches < right.branches;
}

// Whether `name` is a directory of what only a prover runs: the stand-ins of
// its proofs. No test can run them, so a project's first proof with some adds
// it.
bool IsOfProofs(std::string_view name) {
  return absl::EndsWith(name, "/proof_only/");
}

std::string LoweredFrom(const Floor &old_floor, const Floor &floor) {
  if (old_floor.directories.empty()) return "";
  std::string faults;
  for (const auto &[directory, old] : old_floor.directories) {
    auto now = floor.directories.find(directory);
    if (now == floor.directories.end()) {
      absl::StrAppendFormat(&faults, "FAIL: the floor of %s is gone\n",
                            directory);
    } else if (IsBelow(now->second, old)) {
      absl::StrAppendFormat(
          &faults, "FAIL: the floor of %s was %s: it is only ever raised\n",
          directory, Shown(old));
    }
  }
  for (const std::string &name : floor.unmeasured) {
    if (!old_floor.unmeasured.contains(name) && !IsOfProofs(name)) {
      absl::StrAppendFormat(
          &faults, "FAIL: %s is new among the unmeasured: test it\n", name);
    }
  }
  return faults;
}

bool IsMeasured(std::string_view file, const Report &report) {
  auto found = report.files.find(file);
  return found != report.files.end() && found->second.lines > 0;
}

// The faults of the files that the report leaves out, or that `floor` wrongly
// says it does.
std::string UnmeasuredFaults(std::string_view sources, const Floor &floor,
                             const Report &report) {
  std::string faults;
  absl::btree_set<std::string> needed;
  for (std::string_view file : absl::StrSplit(sources, '\n')) {
    bool counts = absl::EndsWith(file, ".cc") &&
                  absl::c_any_of(floor.directories, [&](const auto &entry) {
                    return Counts(file, entry.first);
                  });
    if (!counts || IsMeasured(file, report)) continue;
    auto name = absl::c_find_if(floor.unmeasured, [&](std::string_view each) {
      return NameStandsFor(each, file);
    });
    if (name != floor.unmeasured.end()) {
      needed.insert(*name);
    } else {
      absl::StrAppendFormat(&faults, "FAIL: no test measures %s\n", file);
    }
  }
  for (const std::string &name : floor.unmeasured) {
    if (!needed.contains(name)) {
      absl::StrAppendFormat(
          &faults,
          "FAIL: %s is measured or gone: take it out of the unmeasured\n",
          name);
    }
  }
  return faults;
}

}  // namespace

absl::StatusOr<std::vector<std::string>> UnmeasuredNames(
    std::string_view floor) {
  ASSIGN_OR_RETURN(Floor parsed, ParseFloor(floor));
  return std::vector<std::string>(parsed.unmeasured.begin(),
                                  parsed.unmeasured.end());
}

bool NameStandsFor(std::string_view name, std::string_view file) {
  return name == file ||
         (absl::EndsWith(name, "/") && absl::StartsWith(file, name));
}

absl::StatusOr<CoverageJudgement> JudgeCoverage(std::string_view lcov,
                                                std::string_view floor,
                                                std::string_view old_floor,
                                                std::string_view sources) {
  ASSIGN_OR_RETURN(Floor least, ParseFloor(floor));
  if (least.directories.empty()) {
    return InvalidArgumentErrorBuilder() << "the floor names no directory";
  }
  ASSIGN_OR_RETURN(Floor before, ParseFloor(old_floor));
  ASSIGN_OR_RETURN(Report report, ReadReport(lcov, least.racy));

  CoverageJudgement judgement;
  std::string faults = report.impossible_counts;
  for (const auto &[directory, percentages] : least.directories) {
    Totals totals = TotalsBelow(directory, report);
    Percentages measured = {
        .lines = PercentageOf(totals.lines_run, totals.lines),
        .branches = PercentageOf(totals.branches_run, totals.branches)};
    absl::StrAppendFormat(
        &judgement.report,
        "%s %s (%d of %d lines, %d of %d branches; the floor is %s)\n",
        directory, Shown(measured), totals.lines_run, totals.lines,
        totals.branches_run, totals.branches, Shown(percentages));
    if (totals.lines == 0) {
      absl::StrAppendFormat(&faults, "FAIL: the report has no line of %s\n",
                            directory);
    } else if (IsBelow(measured, percentages)) {
      absl::StrAppendFormat(
          &faults, "FAIL: %s is below its floor: test the change\n", directory);
    }
  }
  faults += UnmeasuredFaults(sources, least, report);
  for (const std::string &name : least.racy) {
    if (absl::c_none_of(report.files, [&](const auto &entry) {
          return NameStandsFor(name, entry.first);
        })) {
      absl::StrAppendFormat(&faults,
                            "FAIL: %s is racy and not in the report: take it "
                            "out of the racy\n",
                            name);
    }
  }
  faults += LoweredFrom(before, least);
  judgement.passed = faults.empty();
  judgement.report += faults;
  return judgement;
}

}  // namespace bedrock
