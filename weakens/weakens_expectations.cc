// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "weakens/weakens_expectations.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/container/flat_hash_map.h"
#include "absl/strings/ascii.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/strings/str_split.h"
#include "weakens/weakens.h"
#include "weakens/weakens_config.h"

namespace groundrules {
namespace {

// A line of a file: what it is about, and what it says of it.
struct Entry {
  std::string key;
  int64_t number = 0;     // of kLeast and kMost
  std::string text = {};  // the line, without the whitespace at its ends
  int line = 0;
};

bool IsNumbered(ExpectationKind kind) {
  return kind == ExpectationKind::kLeast || kind == ExpectationKind::kMost;
}

// `NAME... NUMBER`, before a comment. None for a line without a number, whose
// entry then counts as gone.
std::optional<Entry> NumberedEntry(std::string_view text) {
  std::vector<std::string_view> words =
      absl::StrSplit(text.substr(0, text.find('#')), absl::ByAnyChar(" \t"),
                     absl::SkipEmpty());
  Entry entry;
  if (words.size() < 2 || !absl::SimpleAtoi(words.back(), &entry.number)) {
    return std::nullopt;
  }
  words.pop_back();
  entry.key = absl::StrJoin(words, " ");
  return entry;
}

// The entry of the line `raw`, which is not blank and no comment.
std::optional<Entry> ParseEntry(ExpectationKind kind, std::string_view raw) {
  std::string_view text = absl::StripAsciiWhitespace(raw);
  if (IsNumbered(kind)) return NumberedEntry(text);
  if (kind == ExpectationKind::kNames) {
    return Entry{.key = std::string(text.substr(0, text.find_first_of(" \t")))};
  }
  if (kind == ExpectationKind::kRows) {
    return Entry{.key = std::string(absl::StripAsciiWhitespace(
                     text.substr(0, text.find(" | "))))};
  }
  return Entry{.key = std::string(raw)};  // a pattern may end in a space
}

// Whether the number of `is` allows a run that the one of `was` refuses.
bool IsLooser(ExpectationKind kind, const Entry &was, const Entry &is) {
  return kind == ExpectationKind::kLeast ? is.number < was.number
                                         : is.number > was.number;
}

struct Entries {
  std::vector<Entry> in_order;
  absl::flat_hash_map<std::string, size_t> places;  // in `in_order`, by key

  const Entry *absl_nullable Find(const std::string &key) const {
    auto at = places.find(key);
    return at == places.end() ? nullptr : &in_order[at->second];
  }
};

// The entries of `contents`. Of two lines about the same thing the looser one
// counts, since a program may read either. A line of a golden file is an entry
// each time that it is there.
Entries ReadEntries(ExpectationKind kind, std::string_view contents) {
  Entries entries;
  absl::flat_hash_map<std::string, int> seen;
  int number = 0;
  for (std::string_view raw : absl::StrSplit(contents, '\n')) {
    ++number;
    std::string_view text = absl::StripAsciiWhitespace(raw);
    if (text.empty() || text.starts_with('#')) continue;
    std::optional<Entry> entry = ParseEntry(kind, raw);
    if (!entry.has_value()) continue;
    if (int times = ++seen[entry->key];
        kind == ExpectationKind::kGolden && times > 1) {
      absl::StrAppend(&entry->key, " [", times, "]");
    }
    entry->text = std::string(text);
    entry->line = number;
    auto [at, is_new] =
        entries.places.emplace(entry->key, entries.in_order.size());
    if (is_new) {
      entries.in_order.push_back(*std::move(entry));
    } else if (IsLooser(kind, entries.in_order[at->second], *entry)) {
      entries.in_order[at->second] = *std::move(entry);
    }
  }
  return entries;
}

// What an entry that was not there before does; empty: it asks for more.
std::string_view AddedRule(ExpectationKind kind) {
  if (IsNumbered(kind)) return {};
  return kind == ExpectationKind::kGolden
             ? "an added or changed line of an expected output"
             : "an entry added to a list of what may fail or not run";
}

// What an entry that is gone did; empty: nothing that a run is held to.
std::string_view RemovedRule(ExpectationKind kind) {
  if (kind == ExpectationKind::kGolden) {
    return "a removed line of an expected output";
  }
  return IsNumbered(kind) ? "a removed number: nothing holds a run to it"
                          : std::string_view();
}

std::string_view LooserRule(ExpectationKind kind) {
  return kind == ExpectationKind::kLeast
             ? "a lowered number: a run may do less than before"
             : "a raised number: a run may cost more than before";
}

}  // namespace

std::vector<WeakensFinding> ExpectationFindings(ExpectationKind kind,
                                                const FileDiff &file) {
  Entries before = ReadEntries(kind, file.old_contents);
  Entries after = ReadEntries(kind, file.new_contents);
  std::vector<WeakensFinding> findings;
  if (std::string_view rule = RemovedRule(kind); !rule.empty()) {
    for (const Entry &was : before.in_order) {
      if (after.Find(was.key) != nullptr) continue;
      findings.push_back({.kind = WeakensFindingKind::kLoosened,
                          .name = was.key,
                          .file = file.path,
                          .line = was.line,
                          .old_text = was.text,
                          .rule = std::string(rule)});
    }
  }
  for (const Entry &is : after.in_order) {
    const Entry *absl_nullable was = before.Find(is.key);
    std::string_view rule = was == nullptr ? AddedRule(kind) : LooserRule(kind);
    if (rule.empty() || (was != nullptr && !IsLooser(kind, *was, is))) continue;
    findings.push_back({.kind = WeakensFindingKind::kLoosened,
                        .name = is.key,
                        .file = file.path,
                        .line = is.line,
                        .old_text = was == nullptr ? "" : was->text,
                        .new_text = is.text,
                        .rule = std::string(rule)});
  }
  return findings;
}

}  // namespace groundrules
