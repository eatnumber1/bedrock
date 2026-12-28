// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/table_rows.h"

#include <string>
#include <string_view>
#include <vector>

#include "absl/strings/ascii.h"
#include "absl/strings/str_split.h"
#include "checks/source_tree.h"

namespace groundrules {

std::vector<std::vector<std::string>> TableRows(const SourceTree &tree,
                                                std::string_view path) {
  std::vector<std::vector<std::string>> rows;
  for (std::string_view line : TextLines(tree.Text(path).value_or(""))) {
    line = absl::StripAsciiWhitespace(line);
    if (line.empty() || line.starts_with('#')) continue;
    std::vector<std::string> &row = rows.emplace_back();
    for (std::string_view field : absl::StrSplit(line, '|')) {
      row.emplace_back(absl::StripAsciiWhitespace(field));
    }
  }
  return rows;
}

}  // namespace groundrules
