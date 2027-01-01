// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/redundant_tests/catches_lines.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/base/no_destructor.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/status.h"
#include "re2/re2.h"

namespace bedrock {
namespace {

// Whether `end`, what a line has after the mistake, says which kind it is, or
// why it is none. WHAT is what redundant_tests_main.cc has in that place.
bool SaysTheKind(std::string_view end) {
  if (!absl::ConsumePrefix(&end, "; kind: ") || end == "WHAT") return false;
  return !absl::ConsumePrefix(&end, "none") || absl::StartsWith(end, ": ");
}

// Each part of `messages` that starts with "Catches:", with the indented lines
// that it goes on in, as one line.
std::vector<std::string> LinesOf(std::string_view messages) {
  static const absl::NoDestructor<RE2> kLine(
      R"((?m)(^Catches:[^\n]*(?:\n[ \t]+[^\n]*)*))");
  std::vector<std::string> lines;
  std::string line;
  while (RE2::FindAndConsume(&messages, *kLine, &line)) {
    absl::RemoveExtraAsciiWhitespace(&line);
    lines.push_back(line);
  }
  return lines;
}

// The line of a kernel fact, as a citation has it
// (docs/rules/style/kernel-citation-form.md). No words of the author's own may
// follow: nothing could check them.
const RE2 &KernelForm() {
  static const absl::NoDestructor<RE2> kForm(
      R"(Catches: (\w+\.\w+) pins the kernel's )"
      R"((`(?:\w[\w.-]*/)+[\w.-]+\.[ch]:[A-Za-z_]\w*` )"
      R"(\(Linux v\d+(?:\.\d+)+(?:-rc\d+)?\)))");
  return *kForm;
}

}  // namespace

std::vector<KernelFact> ParseKernelFacts(std::string_view messages) {
  std::vector<KernelFact> facts;
  for (const std::string &line : LinesOf(messages)) {
    KernelFact fact;
    if (RE2::FullMatch(line, KernelForm(), &fact.test, &fact.function)) {
      facts.push_back(std::move(fact));
    }
  }
  return facts;
}

absl::StatusOr<std::vector<NamedMistake>> ParseCatchesLines(
    std::string_view messages) {
  static const absl::NoDestructor<RE2> kForm(
      R"(Catches: (\w+\.\w+) in ([^\s:]+): `([^`]+)` becomes `([^`]*)`(.*))");
  std::vector<NamedMistake> mistakes;
  for (const std::string &line : LinesOf(messages)) {
    if (RE2::FullMatch(line, KernelForm())) continue;
    NamedMistake mistake;
    std::string end;
    if (!RE2::FullMatch(line, *kForm, &mistake.test, &mistake.file,
                        &mistake.before, &mistake.after, &end)) {
      return InvalidArgumentErrorBuilder()
             << "'" << line
             << "' is not `Catches: SUITE.CASE in FILE: `OLD` becomes `NEW``"
             << " or `Catches: SUITE.CASE pins the kernel's `FILE:FUNCTION`"
             << " (Linux vVERSION)`";
    }
    std::string_view kind = end;
    mistake.hangs = absl::ConsumePrefix(&kind, "; hangs");
    if (!SaysTheKind(kind)) {
      return InvalidArgumentErrorBuilder()
             << "the Catches line of " << mistake.test
             << " does not say whether redundant_tests makes such mistakes "
                "itself now; fix: add the kind to tools/redundant_tests/"
                "switched_mistakes.h of bedrock, with this mistake as its "
                "test, and end the line with `; kind: ` and its name, or with "
                "`; kind: none: ` and why the mistake is of no kind";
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
