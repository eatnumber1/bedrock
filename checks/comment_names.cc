// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/comment_names.h"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/base/no_destructor.h"
#include "absl/container/btree_map.h"
#include "absl/container/flat_hash_set.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "checks/comment_text.h"
#include "checks/source_tree.h"
#include "checks/tree_refusal.h"
#include "groundrules/refusal.h"
#include "re2/re2.h"

namespace groundrules {
namespace {

constexpr Rule kNamesRule("docs/rules/style/no-step-numbers-in-comments.md");

using Words = absl::flat_hash_set<std::string>;

void AddWords(std::string_view text, Words &words) {
  for (std::string_view word :
       absl::StrSplit(text, absl::ByAsciiWhitespace(), absl::SkipEmpty())) {
    words.emplace(word);
  }
}

// `text` with a space for each character that no name has.
std::string NamesAlone(std::string text) {
  for (char &c : text) {
    if (!absl::ascii_isalnum(static_cast<unsigned char>(c)) && c != '_') {
      c = ' ';
    }
  }
  return text;
}

// The names that our code has, and those of our files.
Words NamesOfTheCode(const SourceTree &tree) {
  Words words;
  for (const auto &[path, text] : tree.files()) {
    std::string_view name = BaseName(path);
    words.emplace(name);
    AddWords(NamesAlone(std::string(name)), words);
    if (text.has_value() &&
        (HasKnownComments(path) || path.ends_with(".proto") ||
         path.ends_with(".tla"))) {
      AddWords(NamesAlone(WithoutCommentsOf(path, *text)), words);
    }
  }
  // The names of absl::StatusCode, which a comment writes without their class.
  for (std::string_view code :
       {"AlreadyExists", "DataLoss", "DeadlineExceeded", "FailedPrecondition",
        "InvalidArgument", "NotFound", "OutOfRange", "PermissionDenied",
        "ResourceExhausted"}) {
    words.emplace(code);
  }
  return words;
}

// The CamelCase names of `comment`.
std::vector<std::string> CamelCaseNames(std::string_view comment) {
  static const absl::NoDestructor<RE2> kCamelCase("(?:[A-Z][a-z0-9]+){2,}");
  std::string text = NamesAlone(std::string(comment));
  std::vector<std::string> names =
      absl::StrSplit(text, absl::ByChar(' '), absl::SkipEmpty());
  std::erase_if(names, [](const std::string &name) {
    return !RE2::FullMatch(name, *kCamelCase);
  });
  return names;
}

// The names of tools/comment_names_outside.txt, by line number: each is
// followed by a tab and where it comes from.
struct OutsideNames {
  absl::btree_map<int, std::string> by_line;
  std::vector<TreeRefusal> refusals;
};

constexpr std::string_view kOutsideNames = "tools/comment_names_outside.txt";

OutsideNames ReadOutsideNames(const SourceTree &tree) {
  OutsideNames names;
  int number = 0;
  for (std::string_view line :
       TextLines(tree.Text(kOutsideNames).value_or(""))) {
    ++number;
    if (absl::StripAsciiWhitespace(line).empty() || line.starts_with('#')) {
      continue;
    }
    std::pair<std::string_view, std::string_view> row =
        absl::StrSplit(line, absl::MaxSplits('\t', 1));
    names.by_line[number] = absl::StripAsciiWhitespace(row.first);
    if (!absl::StripAsciiWhitespace(row.second).empty()) continue;
    names.refusals.push_back(
        {.path = std::string(kOutsideNames),
         .refusal = Refusal(
             Phrase::About(absl::StrCat(kOutsideNames, ":", number),
                           "row has no source (NAME<tab>where it comes from)"),
             Phrase(
                 "write the project or file the name comes from after a tab"),
             kNamesRule)});
  }
  return names;
}

// A name in a comment, and where it is.
struct NameInComment {
  std::string name;
  std::string path;
  int line = 0;
};

// The names in the comments of our C and C++.
std::vector<NameInComment> NamesInComments(const SourceTree &tree) {
  std::vector<NameInComment> names;
  for (const SourceFile &file : FilesOf(tree, [](std::string_view path) {
         return !path.starts_with("third_party/") &&
                (IsCxxFile(path) || path.ends_with(".c"));
       })) {
    for (const auto &[number, line] : ReadComments(file.path, file.text)) {
      if (absl::StrContains(line.text, "SPDX-License-Identifier")) continue;
      for (std::string &name : CamelCaseNames(line.text)) {
        names.push_back(
            {.name = std::move(name), .path = file.path, .line = number});
      }
    }
  }
  return names;
}

}  // namespace

std::vector<TreeRefusal> CommentNames(const SourceTree &tree) {
  Words words = NamesOfTheCode(tree);
  auto [outside, refusals] = ReadOutsideNames(tree);
  for (const auto &[number, name] : outside) words.insert(name);
  Words used;
  for (const auto &[name, path, line] : NamesInComments(tree)) {
    used.insert(name);
    if (words.contains(name)) continue;
    refusals.push_back(
        {.path = path,
         .refusal = Refusal(
             Phrase::About(absl::StrCat(path, ":", line), "names ", name,
                           ", which exists nowhere in the code"),
             Phrase("name what does this now, or drop the name; a name from "
                    "another project goes in ",
                    kOutsideNames, " with its source"),
             kNamesRule)});
  }
  for (const auto &[number, name] : outside) {
    if (used.contains(name)) continue;
    refusals.push_back(
        {.path = std::string(kOutsideNames),
         .refusal =
             Refusal(Phrase::About(absl::StrCat(kOutsideNames, ":", number),
                                   "lists ", name, ", which no comment names"),
                     Phrase("delete the row"), kNamesRule)});
  }
  return refusals;
}

}  // namespace groundrules
