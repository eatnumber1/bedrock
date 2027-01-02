// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The diff-coverage check: every line and branch that a change adds or touches
// has a hit in the coverage report, or a row in the project's list. The floor
// (coverage_floor.h) holds only the totals, so without this a new line that no
// test runs passes while the total stays above it.
#ifndef BEDROCK_TOOLS_COVERAGE_DIFF_COVERAGE_H_
#define BEDROCK_TOOLS_COVERAGE_DIFF_COVERAGE_H_

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/container/btree_map.h"
#include "absl/status/statusor.h"
#include "tools/coverage/moved_functions.h"

namespace bedrock {

// What a report says of a line.
struct LineCoverage {
  // Nothing if the line is not executable: a comment, a declaration.
  std::optional<uint64_t> hits;
  // How often each branch was taken, by its block and its number there.
  absl::btree_map<std::pair<uint64_t, uint64_t>, uint64_t> branches;
};
// By the file and the number of the line.
using CoverageReport =
    absl::btree_map<std::string, absl::btree_map<int, LineCoverage>>;

// Reads Bazel's combined lcov report. The counts of a file that it has more
// than once are added up; one that it measured no line of is left out.
absl::StatusOr<CoverageReport> ParseCoverageReport(std::string_view lcov);

struct ChangedLine {
  int number = 0;
  std::string text;
};
using ChangedLines = absl::btree_map<std::string, std::vector<ChangedLine>>;

// The lines of the new side that a diff of `git diff -U0` adds or changes. A
// name that git quotes is an error: nothing would match it.
absl::StatusOr<ChangedLines> ParseChangedLines(std::string_view diff);

// A row of the table under "## Exempt changed lines" in a Markdown file. It
// exempts the lines of the file that have the text in them; the text "(no
// coverage record)" exempts a file that the report does not have.
struct Exemption {
  std::string file;
  std::string text;
  std::string reason;
};
absl::StatusOr<std::vector<Exemption>> ParseExemptions(
    std::string_view document);

struct DiffCoverageRules {
  // The directories, or other starts of a path, that are judged.
  std::vector<std::string> prefixes = {};
  // The files, and the directories with a `/`, that no test measures: one of
  // them needs no record. With a record it is judged by that.
  std::vector<std::string> unmeasured = {};
  // Those that the floor names as racy: a count of a branch of theirs that went
  // below zero is no run.
  std::vector<std::string> racy = {};
  std::vector<Exemption> exemptions = {};
  // The file the exemptions are from, for the report. Empty for none.
  std::string exemptions_file = {};
  // The functions that the change only moved (moved_functions.h).
  std::vector<MovedFunction> moved = {};
  // The files and directories that no test measured before the change.
  std::vector<std::string> unmeasured_before = {};
};

// The files that `exemptions` have for want of a record.
std::vector<std::string> FilesWithNoRecord(
    const std::vector<Exemption> &exemptions);

struct DiffCoverageVerdict {
  bool passed = false;
  // A line for each changed line that has a row, or is uncovered in a function
  // that moved, and for each finding; then the summary.
  std::string report;
};

// Judges the changed .cc, .h and .c files that `rules` name. Not the tests
// (*_test.cc, testonly/): what coverage measures is the code under test.
//
// A .cc or .c file that the report does not have is a finding: nothing that
// was measured links it. It passes if rows match every one of its changed
// lines, or if it is unmeasured. A header without a record is none: its lines
// are in the records of what includes it. An uncovered line is none in a
// function that only moved, from a file that was judged too: nor would it be
// one there. In neither place is it seen that the line was covered before: the
// floor's totals hold that.
DiffCoverageVerdict JudgeDiffCoverage(const ChangedLines &changed,
                                      const CoverageReport &report,
                                      const DiffCoverageRules &rules);

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_COVERAGE_DIFF_COVERAGE_H_
