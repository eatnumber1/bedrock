// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/confession_comments.h"

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

#include "absl/base/no_destructor.h"
#include "absl/container/btree_map.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "groundrules/refusal.h"
#include "re2/re2.h"
#include "tools/style/cxx_text.h"

namespace groundrules {
namespace {

// `line` of a comment without what opens and closes it.
std::string_view WordsOf(std::string_view line) {
  constexpr std::string_view kMarks = " \t\r/*";
  line.remove_prefix(std::min(line.find_first_not_of(kMarks), line.size()));
  return line.substr(0, line.find_last_not_of(kMarks) + 1);
}

// What the comments of `text` say, by the line's number, from 1.
absl::btree_map<int, std::string> CommentWords(std::string_view text) {
  absl::btree_map<int, std::string> words;
  for (const dcfs::CxxComment &comment : dcfs::CxxComments(text)) {
    int number = comment.line;
    for (std::string_view line : absl::StrSplit(comment.text, '\n')) {
      absl::StrAppend(&words[number], WordsOf(line), " ");
      ++number;
    }
  }
  return words;
}

// The words that say that code is for a case that never comes, or empty.
std::string Confession(std::string_view words) {
  static const absl::NoDestructor<RE2> kConfession(
      R"((?i)\b((?:cannot|can't|shouldn't)\s+happen|just\s+in\s+case|)"
      R"(be\s+exact\s+anyway|defensive|paranoia|for\s+safety)\b)");
  std::string found;
  RE2::PartialMatch(words, *kConfession, &found);
  return found;
}

}  // namespace

std::vector<Refusal> ConfessionComments(std::string_view path,
                                        std::string_view text) {
  std::vector<Refusal> refusals;
  absl::btree_map<int, std::string> comments = CommentWords(text);
  for (const auto &[number, words] : comments) {
    std::string found = Confession(words);
    // A phrase may go on in the next line, which is asked for its own.
    auto next = comments.find(number + 1);
    if (found.empty() && next != comments.end() &&
        Confession(next->second).empty()) {
      found = Confession(absl::StrCat(words, next->second));
    }
    if (found.empty()) continue;
    refusals.emplace_back(
        Phrase::About(absl::StrCat(path, ":", number),
                      "says that its code is for a case that never comes (",
                      found, ")"),
        Phrase("change the design so that the case is impossible and needs no "
               "branch, such as with a type that cannot hold it; do not just "
               "delete or reword the comment. Where no design can, make the "
               "branch a RET_CHECK that names the invariant; if an input does "
               "reach it, name the input; if the comment is about no branch, "
               "say what always holds"),
        Rule("docs/rules/style/reachable-cause.md"));
  }
  return refusals;
}

}  // namespace groundrules
