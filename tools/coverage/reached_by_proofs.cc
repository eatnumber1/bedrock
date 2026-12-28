// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/coverage/reached_by_proofs.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "absl/container/btree_set.h"
#include "absl/container/flat_hash_map.h"
#include "absl/functional/function_ref.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/status.h"
#include "tools/coverage/only_closes/only_closes.h"

namespace bedrock {
namespace {

using Lines = absl::btree_set<size_t>;

absl::StatusOr<absl::flat_hash_map<std::string, Lines>> ReadReached(
    std::string_view reached) {
  absl::flat_hash_map<std::string, Lines> files;
  for (std::string_view line :
       absl::StrSplit(reached, '\n', absl::SkipEmpty())) {
    std::string_view place = line;
    bool is_reached = absl::ConsumePrefix(&place, "reached ");
    bool is_known = is_reached || absl::ConsumePrefix(&place, "missed ");
    std::vector<std::string_view> parts = absl::StrSplit(place, ':');
    size_t number = 0;
    if (!is_known || parts.size() != 2 ||
        !absl::SimpleAtoi(parts[1], &number)) {
      return InvalidArgumentErrorBuilder()
             << "neither `reached FILE:LINE` nor `missed FILE:LINE`: " << line;
    }
    if (is_reached) files[parts[0]].insert(number);
  }
  return files;
}

// The number that a record of `kind` (`DA:` and so on) begins with.
std::optional<size_t> LineOf(std::string_view record, std::string_view kind) {
  size_t number = 0;
  if (!absl::ConsumePrefix(&record, kind) ||
      !absl::SimpleAtoi(record.substr(0, record.find(',')), &number)) {
    return std::nullopt;
  }
  return number;
}

std::string_view LastField(std::string_view record) {
  return record.substr(record.rfind(',') + 1);
}

// The lines that no test ran.
Lines NotRun(const std::vector<std::string_view> &records) {
  Lines lines;
  for (std::string_view record : records) {
    std::optional<size_t> line = LineOf(record, "DA:");
    if (line.has_value() && LastField(record) == "0") lines.insert(*line);
  }
  return lines;
}

// Of `not_run`, the lines that count by `reached`.
Lines Added(const Lines &not_run, const Lines &reached,
            std::string_view source) {
  std::vector<std::string_view> text = absl::StrSplit(source, '\n');
  Lines added;
  for (size_t line : not_run) {
    bool closes = line > 1 && line <= text.size() && OnlyCloses(text[line - 1]);
    if (reached.contains(line) ||
        (closes && (reached.contains(line - 1) || added.contains(line - 1)))) {
      added.insert(line);
    }
  }
  return added;
}

// How many records of a kind there were, and how many with a hit.
class Totals {
 public:
  void Count(std::string_view record) {
    std::string_view count = LastField(record);
    ++found_;
    if (count != "0" && count != "-") ++hit_;
  }

  // `record`, or the total anew if it is this one's: `found` and `hit` are what
  // each begins with. It comes after what it counts.
  std::string Corrected(std::string_view record, std::string_view found,
                        std::string_view hit) const {
    if (record.starts_with(found)) return absl::StrCat(found, found_);
    if (record.starts_with(hit)) return absl::StrCat(hit, hit_);
    return std::string(record);
  }

 private:
  int found_ = 0;
  int hit_ = 0;
};

// Adds to `made` the records of one file, with the lines of `added` as run.
void AddWith(const Lines &added, const std::vector<std::string_view> &records,
             CoverageWithProofs &made) {
  made.lines_added += added.size();
  Totals lines;
  Totals branches;
  for (std::string_view record : records) {
    std::optional<size_t> branch = LineOf(record, "BRDA:");
    if (branch.has_value() && added.contains(*branch)) {
      ++made.branches_left_out;
      continue;
    }
    std::optional<size_t> line = LineOf(record, "DA:");
    std::string written = branches.Corrected(
        lines.Corrected(record, "LF:", "LH:"), "BRF:", "BRH:");
    if (line.has_value() && added.contains(*line)) {
      written = absl::StrCat("DA:", *line, ",1");
    }
    if (line.has_value()) lines.Count(written);
    if (branch.has_value()) branches.Count(written);
    absl::StrAppend(&made.lcov, written, "\n");
  }
}

}  // namespace

absl::StatusOr<CoverageWithProofs> AddReachedLines(
    std::string_view lcov, std::string_view reached,
    absl::FunctionRef<absl::StatusOr<std::string>(std::string_view path)>
        source_of) {
  ASSIGN_OR_RETURN(auto files, ReadReached(reached));
  CoverageWithProofs made;
  std::vector<std::string_view> records;
  std::string_view path;
  for (std::string_view record : absl::StrSplit(lcov, '\n')) {
    records.push_back(record);
    if (record.starts_with("SF:")) path = absl::StripPrefix(record, "SF:");
    if (record != "end_of_record") continue;
    Lines added;
    auto file = files.find(path);
    if (file != files.end()) {
      ASSIGN_OR_RETURN(std::string source, source_of(path));
      added = Added(NotRun(records), file->second, source);
    }
    if (added.empty()) {
      for (std::string_view same : records) {
        absl::StrAppend(&made.lcov, same, "\n");
      }
    } else {
      AddWith(added, records, made);
    }
    records.clear();
    path = "";
  }
  if (!path.empty()) {
    return InvalidArgumentErrorBuilder()
           << "the report ends within the record of " << path;
  }
  return made;
}

}  // namespace bedrock
