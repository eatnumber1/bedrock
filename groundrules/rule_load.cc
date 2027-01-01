// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "groundrules/rule_load.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/container/btree_map.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/strip.h"
#include "absl/types/span.h"
#include "bedrock/status.h"
#include "bedrock/whole_file.h"
#include "groundrules/rule_check.h"
#include "groundrules/rule_file.h"
#include "groundrules/rule_language.h"

namespace groundrules {
namespace {

constexpr std::string_view kRulesDirectory = "docs/rules/";

// The id of a rule file: docs/rules/process/worktrees.md is process/worktrees.
absl::StatusOr<std::string> IdOf(std::string_view path) {
  size_t start = path.rfind(kRulesDirectory);
  if (start == std::string_view::npos ||
      (start > 0 && path[start - 1] != '/')) {
    return bedrock::InvalidArgumentErrorBuilder()
           << "a rule file is below " << kRulesDirectory;
  }
  std::string_view id = path.substr(start + kRulesDirectory.size());
  absl::ConsumeSuffix(&id, ".md");
  return std::string(id);
}

// A rule file that is read, with its id.
struct Read {
  std::string id;
  RuleFile file;
};

absl::StatusOr<std::vector<Read>> ReadFiles(
    absl::Span<const std::string> paths) {
  std::vector<Read> files;
  for (const std::string &path : paths) {
    ASSIGN_OR_RETURN(std::string text, bedrock::ReadFileToString(path));
    ASSIGN_OR_RETURN(RuleFile file, ParseRuleFile(text),
                     _.SetPrepend() << path << ": ");
    if (file.values.contains("source")) continue;
    ASSIGN_OR_RETURN(std::string id, IdOf(path));
    files.push_back({.id = std::move(id), .file = std::move(file)});
  }
  return files;
}

void AddSentences(const Read &read,
                  const std::vector<std::string> &exception_to,
                  LoadedRules &loaded) {
  for (const std::string &sentence : RuleSentences(read.file)) {
    absl::StatusOr<RuleSentence> parsed =
        ParseRuleSentence(sentence, loaded.words);
    if (!parsed.ok()) {
      loaded.not_read.push_back(absl::StrCat(
          read.id, ": ", sentence, " (",
          parsed.status().ToString(absl::StatusToStringMode::kWithNoExtraData),
          ")"));
      continue;
    }
    loaded.rules.push_back({.id = read.id,
                            .exception_to = exception_to,
                            .sentence = *std::move(parsed)});
  }
}

}  // namespace

absl::StatusOr<LoadedRules> LoadRules(absl::Span<const std::string> word_lists,
                                      absl::Span<const std::string> files) {
  std::vector<WordList::File> lists;
  for (const std::string &path : word_lists) {
    ASSIGN_OR_RETURN(std::string words, bedrock::ReadFileToString(path));
    lists.push_back({.path = path, .contents = std::move(words)});
  }
  ASSIGN_OR_RETURN(WordList words, WordList::ParseFiles(lists));
  LoadedRules loaded{.words = std::move(words)};
  ASSIGN_OR_RETURN(std::vector<Read> reads, ReadFiles(files));

  // A rule names the rules it is an exception to by their `id:` values; the
  // rules are compared by their file ids. A name of a rule that is not read
  // is no exception here.
  absl::btree_map<std::string, std::string> file_id_of;
  for (const Read &read : reads) {
    auto id = read.file.values.find("id");
    if (id != read.file.values.end()) file_id_of[id->second] = read.id;
  }
  for (const Read &read : reads) {
    std::vector<std::string> exception_to;
    auto names = read.file.lists.find("exception_to");
    if (names != read.file.lists.end()) {
      for (const std::string &name : names->second) {
        auto target = file_id_of.find(name);
        if (target != file_id_of.end()) exception_to.push_back(target->second);
      }
    }
    AddSentences(read, exception_to, loaded);
  }
  return loaded;
}

}  // namespace groundrules
