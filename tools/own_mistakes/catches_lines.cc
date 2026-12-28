// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/own_mistakes/catches_lines.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "absl/base/no_destructor.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/strings/str_split.h"
#include "bedrock/status.h"
#include "re2/re2.h"

namespace bedrock {

absl::StatusOr<std::vector<NamedMistake>> ParseCatchesLines(
    std::string_view messages) {
  static const absl::NoDestructor<RE2> kLine(
      R"((?m)^Catches:[^\n]*(?:\n[ \t]+[^\n]*)*)");
  static const absl::NoDestructor<RE2> kForm(
      "Catches: (\\w+\\.\\w+) in ([^\\s:]+): `([^`]+)` becomes `([^`]*)`");
  std::vector<NamedMistake> mistakes;
  std::string line;
  while (RE2::FindAndConsume(&messages,
                             absl::StrCat("(", kLine->pattern(), ")"), &line)) {
    absl::RemoveExtraAsciiWhitespace(&line);
    NamedMistake mistake;
    if (!RE2::FullMatch(line, *kForm, &mistake.test, &mistake.file,
                        &mistake.before, &mistake.after)) {
      return InvalidArgumentErrorBuilder()
             << "'" << line
             << "' is not `Catches: SUITE.CASE in FILE: `OLD` becomes `NEW``";
    }
    mistakes.push_back(mistake);
  }
  return mistakes;
}

absl::StatusOr<std::string> WithNamedMistake(std::string_view text,
                                             const NamedMistake &mistake) {
  std::vector<std::string> words;
  for (std::string_view word : absl::StrSplit(
           mistake.before, absl::ByAsciiWhitespace(), absl::SkipEmpty())) {
    words.push_back(RE2::QuoteMeta(word));
  }
  RE2 before(absl::StrCat("(", absl::StrJoin(words, R"(\s+)"), ")"));
  std::string_view rest = text;
  std::string_view found;
  std::string_view again;
  if (!RE2::FindAndConsume(&rest, before, &found) ||
      RE2::FindAndConsume(&rest, before, &again)) {
    return InvalidArgumentErrorBuilder()
           << mistake.file << " does not have `" << mistake.before << "` once";
  }
  auto start = static_cast<size_t>(found.data() - text.data());
  return absl::StrCat(text.substr(0, start), mistake.after,
                      text.substr(start + found.size()));
}

}  // namespace bedrock
