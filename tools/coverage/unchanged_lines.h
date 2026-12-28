// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The lines of a change that change no behaviour. unchanged_lines_main.cc is
// its command.
#ifndef BEDROCK_TOOLS_COVERAGE_UNCHANGED_LINES_H_
#define BEDROCK_TOOLS_COVERAGE_UNCHANGED_LINES_H_

#include <limits>
#include <string>
#include <string_view>
#include <vector>

#include "absl/container/btree_map.h"

namespace bedrock {

// The namespaces whose declaration (`namespace Q {`, or `namespace OUTER::Q {`
// for the namespace `outer` of the project) the removed lines of `diff` (a
// `git diff -U0`) hold and the added lines do not: candidates of a namespace
// the range retires, which the caller confirms against the tree.
std::vector<std::string> RemovedNamespaces(std::string_view diff,
                                           std::string_view outer);

// The namespaces a range retires, and the namespace of the project, OUTER,
// which they may be in (empty for none).
struct RetiredNamespaces {
  std::string outer = {};
  std::vector<std::string> names = {};
};

// The added lines of one file of a diff: how many there are, and the numbers
// (of the new side) of those that change no behaviour, or hold no code.
struct AddedLines {
  int added = 0;
  std::vector<int> unchanged;
};

// For a file that held a raw string at BASE and holds none at HEAD: every line
// of HEAD is above the first one.
inline constexpr int kNoRawStringAtHead = std::numeric_limits<int>::max();

// The added lines of each file of `diff` (a `git diff -U0`), a file that only
// moved among them, with none. A hunk whose tokens equal the removed ones once
// `Q::` (or `OUTER::Q::`) is deleted for a Q of `retired` is unchanged; else,
// in a hunk of equal size, line i is when it reads as removed line i. White
// space and comments are no tokens, except in the files of `raw_strings` (those
// that hold or held a raw string, each with the line of HEAD where the first
// one starts): there a line must equal the removed one as text, with `Q::`
// deleted. An #include of a header and the lines of a header guard hold no
// code, so they are among the unchanged whatever they were; in a file of
// `raw_strings`, above the first one.
absl::btree_map<std::string, AddedLines> AddedLinesOf(
    std::string_view diff, const RetiredNamespaces &retired,
    const absl::btree_map<std::string, int> &raw_strings);

// The rows of the tool's output: `file ADDED NAME` for each file with a hunk
// and `unchanged LINE NAME` for each of its unchanged lines, and back.
std::string FormatUnchangedRows(
    const absl::btree_map<std::string, AddedLines> &files);
absl::btree_map<std::string, AddedLines> ParseUnchangedRows(
    std::string_view rows);

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_COVERAGE_UNCHANGED_LINES_H_
