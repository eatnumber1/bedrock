// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// Whether the list of what is not proven of a library is as it has to be:
//   proof_list_main REPORT TARGET LIST [--write=DIRECTORY]
// REPORT is that of library_proofs (equivalence.bzl), and LIST the path of the
// list from the root of the repository. TARGET is the test that runs this, for
// what it says. With DIRECTORY, that root, it writes the list instead.
#include <cstddef>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/testonly/files.h"

namespace bedrock {
namespace {

// What makes grows_tool ask for russ's word for each function that a commit
// adds, unless it only got another name (grows/renamed.h).
constexpr std::string_view kShrinks = "# shrink-only: body approval=russ\n";

// Whether `line` says that the function it is left with is not proven.
bool TakesUnproven(std::string_view &line) {
  return absl::ConsumePrefix(&line, "assumes ") ||
         absl::ConsumePrefix(&line, "in part ") ||
         absl::ConsumePrefix(&line, "owed ");
}
// Whether it is of one that a list does not have.
bool IsOfNoList(std::string_view line) {
  return line.starts_with("proven ") || line.starts_with("guarantee ");
}

// `FUNCTION body=HASH` for each function that `report` says is not proven.
absl::StatusOr<std::vector<std::string>> Unproven(std::string_view report) {
  std::vector<std::string> rows;
  // The function whose body is not read yet.
  std::string_view name;
  for (std::string_view line :
       absl::StrSplit(report, '\n', absl::SkipEmpty())) {
    if (absl::ConsumePrefix(&line, "  body ")) {
      if (name.empty()) {
        return InvalidArgumentErrorBuilder() << "one body too many: " << line;
      }
      rows.push_back(absl::StrCat(name, " body=", line));
      name = "";
      continue;
    }
    if (line.starts_with("  ")) continue;
    if (!name.empty()) break;
    if (IsOfNoList(line)) continue;
    if (!TakesUnproven(line)) {
      return InvalidArgumentErrorBuilder() << "not a line of a list: " << line;
    }
    name = line;
  }
  if (name.empty()) return rows;
  return InvalidArgumentErrorBuilder() << "no body of " << name;
}

// The comments that `list` begins with, or those of a new one.
std::string_view HeaderOf(std::string_view list) {
  if (list.empty()) return kShrinks;
  size_t end = 0;
  while (end < list.size() && list[end] == '#') {
    end = list.find('\n', end);
    end = end == std::string_view::npos ? list.size() : end + 1;
  }
  return list.substr(0, end);
}

// Prints each line that `lines` has and `others` has not, after `what`.
void PrintNew(std::string_view what, std::string_view lines,
              std::string_view others) {
  std::vector<std::string_view> these =
      absl::StrSplit(lines, '\n', absl::SkipEmpty());
  std::vector<std::string_view> those =
      absl::StrSplit(others, '\n', absl::SkipEmpty());
  absl::c_sort(these);
  absl::c_sort(those);
  std::vector<std::string_view> added;
  absl::c_set_difference(these, those, std::back_inserter(added));
  for (std::string_view line : added) absl::PrintF("%s: %s\n", what, line);
}

// Whether the list is right, or is written now.
absl::StatusOr<bool> Run(const std::string &report_path,
                         std::string_view target, const std::string &list_path,
                         std::string_view directory) {
  ASSIGN_OR_RETURN(std::string report, ReadFileToString(report_path));
  absl::PrintF("%s", report);
  ASSIGN_OR_RETURN(std::vector<std::string> rows, Unproven(report));
  std::string path =
      directory.empty() ? list_path : absl::StrCat(directory, "/", list_path);
  absl::StatusOr<std::string> list = ReadFileToString(path);
  if (absl::IsNotFound(list.status())) list = "";
  RETURN_IF_ERROR(list.status());
  if (!list->empty() && !list->starts_with(kShrinks)) {
    return InvalidArgumentErrorBuilder()
           << path << " has to begin with: " << kShrinks;
  }
  std::string right(HeaderOf(*list));
  for (const std::string &row : rows) absl::StrAppend(&right, row, "\n");
  if (*list == right || (list->empty() && rows.empty())) return true;
  PrintNew("not in the list", right, *list);
  PrintNew("proven, changed or gone", *list, right);
  if (!directory.empty()) {
    RETURN_IF_ERROR(WriteStringToFile(path, right));
    return true;
  }
  absl::PrintF(
      "fix: write the lines of %s, in the root of the repository, with\n"
      "  bazel run %s -- --write=\"$PWD\"\n"
      "A function that is not proven gets in only under another name or in "
      "another place, with the same body= as on main. Else prove it.\n",
      list_path, target);
  return false;
}

}  // namespace
}  // namespace bedrock

int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::vector<std::string_view> arguments;
  std::string_view directory;
  for (std::string_view argument :
       bedrock::SpanOf(argv, static_cast<size_t>(argc)).subspan(1)) {
    if (!absl::ConsumePrefix(&argument, "--write=")) {
      arguments.push_back(argument);
    } else {
      directory = argument;
    }
  }
  // source: the usage below.
  constexpr size_t kFiles = 3;
  if (arguments.size() != kFiles) {
    absl::PrintF(
        "usage: proof_list_main REPORT TARGET LIST [--write=DIRECTORY]\n");
    return 1;
  }
  absl::StatusOr<bool> is_right =
      bedrock::Run(std::string(arguments[0]), arguments[1],
                   std::string(arguments[2]), directory);
  if (!is_right.ok()) absl::PrintF("%s\n", is_right.status().ToString());
  return is_right.ok() && *is_right ? 0 : 1;
}
