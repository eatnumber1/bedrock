// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/exceptions.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/container/btree_set.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_split.h"
#include "bedrock/status.h"
#include "groundrules/refusal.h"
#include "grows/grows.h"

namespace groundrules {
namespace {

// PATH | REASON | CHECK | COUNT
constexpr std::size_t kFields = 4;

// The row of `line`, or what is wrong with it.
absl::StatusOr<Exception> ReadRow(std::string_view line,
                                  const std::vector<std::string_view> &checks) {
  std::vector<std::string_view> fields = absl::StrSplit(line, '|');
  if (fields.size() != kFields) {
    return absl::InvalidArgumentError("is not `PATH | REASON | CHECK | COUNT`");
  }
  for (std::string_view &field : fields) {
    field = absl::StripAsciiWhitespace(field);
  }
  Exception row = {.path = std::string(fields[0]),
                   .reason = std::string(fields[1]),
                   .check = std::string(fields[2])};
  if (row.path.empty()) return absl::InvalidArgumentError("names no file");
  if (row.reason.empty()) return absl::InvalidArgumentError("has no reason");
  if (!absl::c_linear_search(checks, row.check)) {
    return absl::InvalidArgumentError("names no check of groundrules");
  }
  if (!absl::SimpleAtoi(fields[3], &row.count) || row.count < 1) {
    return absl::InvalidArgumentError("has no count above zero");
  }
  if (row.path == kEveryFile && row.count != 1) {
    return absl::InvalidArgumentError(
        "turns a check off for every file, for which the count is 1");
  }
  return row;
}

}  // namespace

absl::StatusOr<std::vector<Exception>> ParseExceptions(
    std::string_view text, const std::vector<std::string_view> &checks) {
  std::vector<Exception> rows;
  absl::btree_set<std::pair<std::string, std::string>> seen;
  int number = 0;
  for (std::string_view raw : absl::StrSplit(text, '\n')) {
    ++number;
    std::string_view line = absl::StripAsciiWhitespace(raw);
    if (line.empty() || line.front() == '#') continue;
    absl::StatusOr<Exception> row = ReadRow(line, checks);
    if (row.ok() && !seen.emplace(row->check, row->path).second) {
      row = absl::InvalidArgumentError("is there twice");
    }
    if (!row.ok()) {
      return bedrock::InvalidArgumentErrorBuilder()
             << "line " << number << " " << row.status().message() << ": "
             << line;
    }
    rows.push_back(*std::move(row));
  }
  if (rows.empty()) return rows;
  ASSIGN_OR_RETURN(std::optional<ShrinkMarker> marker, ParseShrinkMarker(text));
  if (!marker.has_value() || marker->format != ListFormat::kBarCount ||
      !marker->prefix.empty()) {
    return bedrock::InvalidArgumentErrorBuilder()
           << "the list has no line `" << kShrinkOnlyMarker << " bar-count`";
  }
  return rows;
}

bool IsOff(std::string_view check, const std::vector<Exception> &exceptions) {
  return absl::c_any_of(exceptions, [check](const Exception &row) {
    return row.check == check && row.path == kEveryFile;
  });
}

std::vector<Refusal> AfterExceptions(std::string_view check,
                                     std::string_view path,
                                     std::vector<Refusal> found,
                                     const std::vector<Exception> &exceptions) {
  if (IsOff(check, exceptions)) return {};
  auto row = absl::c_find_if(exceptions, [&](const Exception &exception) {
    return exception.check == check && exception.path == path;
  });
  if (row == exceptions.end()) return found;
  std::size_t count = found.size();
  if (std::cmp_equal(count, row->count)) return {};
  if (std::cmp_less(count, row->count)) found.clear();
  found.emplace_back(
      Phrase::About(path, "breaks ", check, " ", count,
                    " time(s), and the list of exceptions says ", row->count),
      Phrase("fix what is new, or lower the count, or take the row out if "
             "nothing is left"),
      Rule("docs/rules/process/test-weakening.md"));
  return found;
}

}  // namespace groundrules
