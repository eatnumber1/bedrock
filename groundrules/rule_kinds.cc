// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "groundrules/rule_kinds.h"

#include <array>
#include <cstddef>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/container/btree_set.h"
#include "absl/functional/function_ref.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/synchronization/mutex.h"
#include "absl/types/span.h"
#include "groundrules/rule_language.h"

namespace groundrules {
namespace {

// The prepositions that a narrower noun does not make narrower, as in
// rule_language.cc.
constexpr std::array<std::string_view, 4> kExcluding = {"before", "outside",
                                                        "until", "without"};

bool IsName(std::string_view term) { return absl::StrContains(term, '`'); }

// What stands at the end of the qualifier of a noun with this `of` noun.
const std::string &TailOf(const RuleNoun &of) {
  return of.qualifier.empty() ? of.term : of.qualifier;
}

// Whether the qualifier of `noun` is its `of` and `that` alone: a subject's
// phrases are in its words only, and cannot be compared by their structure.
bool IsStructured(const RuleNoun &noun) {
  if (!noun.that.empty()) {
    return absl::EndsWith(noun.qualifier, noun.that.front().text);
  }
  return !noun.of.empty() &&
         absl::EndsWith(noun.qualifier, TailOf(noun.of.front()));
}

bool SameNoun(const RuleNoun &first, const RuleNoun &second) {
  return first.term == second.term && first.qualifier == second.qualifier;
}

bool SameNouns(absl::Span<const RuleNoun> first,
               absl::Span<const RuleNoun> second) {
  return absl::c_equal(first, second, SameNoun);
}

bool SamePhrases(absl::Span<const RulePhrase> first,
                 absl::Span<const RulePhrase> second) {
  return absl::c_equal(first, second,
                       [](const RulePhrase &one, const RulePhrase &other) {
                         return one.text == other.text;
                       });
}

// Whether the two say the same but for the verb and the denial.
bool SameRest(const RuleClause &first, const RuleClause &second) {
  return first.only == second.only &&
         first.either_object == second.either_object &&
         first.states == second.states &&
         SameNouns(first.subjects, second.subjects) &&
         SameNouns(first.objects, second.objects) &&
         SamePhrases(first.phrases, second.phrases);
}

}  // namespace

bool IsDenial(const RuleClause &clause) {
  auto none = [](const RuleNoun &noun) { return noun.none; };
  return clause.negated || absl::c_any_of(clause.subjects, none) ||
         absl::c_any_of(clause.objects, none);
}

const SharedCache::Value &SharedCache::Of(const std::string &key,
                                          absl::FunctionRef<Value()> find) {
  {
    absl::MutexLock lock(mutex_);
    auto found = values_.find(key);
    if (found != values_.end()) return *found->second;
  }
  Value value = find();
  absl::MutexLock lock(mutex_);
  auto [entry, added] = values_.try_emplace(key);
  if (added) entry->second = std::make_unique<Value>(std::move(value));
  return *entry->second;
}

Kinds::Kinds(const WordList &words, Terms defined, Terms overlapping)
    : words_(words), defined_(std::move(defined)), terms_(words.Terms()) {
  // A rule says `be` of the same two terms again and again.
  for (std::pair<std::string, std::string> &pair : overlapping) {
    overlapping_.insert(std::move(pair));
  }
}

bool Kinds::Overlap(std::string_view first, std::string_view second) const {
  // A script test that must be a Bazel target is code that is one: so code and
  // Bazel targets overlap too, as both tests and code have script tests.
  return absl::c_any_of(overlapping_, [&](const auto &pair) {
    const auto &[one, other] = pair;
    return (Meet(first, one) && Meet(second, other)) ||
           (Meet(first, other) && Meet(second, one));
  });
}

bool Kinds::Meet(std::string_view first, std::string_view second) const {
  if (IsKind(first, second) || IsKind(second, first)) return true;
  return absl::c_any_of(
      Below(first).value_or(std::vector<std::string>()),
      [&](const std::string &term) { return IsKind(term, second); });
}

bool Kinds::IsKind(std::string_view narrow, std::string_view broad) const {
  if (words_.IsKindOf(narrow, broad)) return true;
  // Only a definition leads anywhere else.
  if (absl::c_none_of(defined_, [&](const auto &pair) {
        return words_.IsKindOf(narrow, pair.first);
      })) {
    return false;
  }
  absl::btree_set<std::string> seen;
  std::vector<std::string> left = {std::string(narrow)};
  while (!left.empty()) {
    std::string term = std::move(left.back());
    left.pop_back();
    if (!seen.insert(term).second) continue;
    if (words_.IsKindOf(term, broad)) return true;
    for (const auto &[defined, as] : defined_) {
      if (words_.IsKindOf(term, defined)) left.push_back(as);
    }
  }
  return false;
}

std::vector<std::string_view> Kinds::Ends(std::string_view term) const {
  std::vector<std::string_view> ends;
  bool more = true;
  while (more) {
    if (absl::c_binary_search(terms_, term)) ends.push_back(term);
    size_t space = term.find(' ');
    more = space != std::string_view::npos;
    if (more) term.remove_prefix(space + 1);
  }
  return ends;
}

bool Kinds::ShareAnEnd(std::string_view first, std::string_view second) const {
  std::vector<std::string_view> others = Ends(second);
  return absl::c_any_of(Ends(first), [&](std::string_view end) {
    return absl::c_linear_search(others, end);
  });
}

const SharedCache::Value &Kinds::Below(std::string_view term) const {
  return cache_.Of(absl::StrCat("below|", term), [&]() -> SharedCache::Value {
    std::vector<std::string> below;
    for (const std::string &other : terms_) {
      if (IsKind(other, term)) below.push_back(other);
    }
    return below;
  });
}

std::optional<std::vector<std::string>> Kinds::CommonKinds(
    std::string_view first, std::string_view second) const {
  return cache_.Of(absl::StrCat(first, "|", second),
                   [&] { return FindCommon(first, second); });
}

std::optional<std::vector<std::string>> Kinds::FindCommon(
    std::string_view first, std::string_view second) const {
  if (IsName(first) || IsName(second) || ShareAnEnd(first, second) ||
      Overlap(first, second)) {
    return std::nullopt;
  }
  std::vector<std::string> one =
      Below(first).value_or(std::vector<std::string>());
  std::vector<std::string> other =
      Below(second).value_or(std::vector<std::string>());
  std::vector<std::string> both;
  absl::c_set_intersection(one, other, std::back_inserter(both));
  std::vector<std::string> broadest;
  for (const std::string &term : both) {
    bool under = absl::c_any_of(both, [&](const std::string &broad) {
      return IsKind(term, broad) && !IsKind(broad, term);
    });
    if (!under) broadest.push_back(term);
  }
  return broadest;
}

bool Kinds::MayBeOne(std::string_view first, std::string_view second) const {
  if (IsKind(first, second) || IsKind(second, first)) return true;
  std::optional<std::vector<std::string>> common = CommonKinds(first, second);
  return !common.has_value() || !common->empty();
}

// NOLINTBEGIN(misc-no-recursion): each level goes into an `of` or a `that` of
// one sentence.
bool Kinds::NounWithin(const RuleNoun &narrow, const RuleNoun &broad) const {
  if (!IsKind(narrow.term, broad.term)) return false;
  if (broad.qualifier.empty() || broad.qualifier == narrow.qualifier) {
    return true;
  }
  if (!IsStructured(broad)) return false;
  if (!broad.of.empty() &&
      (narrow.of.empty() || !NounWithin(narrow.of[0], broad.of[0]))) {
    return false;
  }
  return broad.that.empty() ||
         (!narrow.that.empty() && ClauseWithin(narrow.that[0], broad.that[0]));
}

bool Kinds::EachCovered(absl::Span<const RuleNoun> broad,
                        absl::Span<const RuleNoun> narrow) const {
  return absl::c_all_of(broad, [&](const RuleNoun &noun) {
    return absl::c_any_of(
        narrow, [&](const RuleNoun &other) { return NounWithin(other, noun); });
  });
}

bool Kinds::ObjectsCovered(const RuleClause &narrow,
                           const RuleClause &broad) const {
  // `A or B` says of neither that it is done.
  if (narrow.either_object) return false;
  if (!broad.either_object) {
    return EachCovered(broad.objects, narrow.objects);
  }
  return absl::c_any_of(broad.objects, [&](const RuleNoun &noun) {
    return EachCovered({noun}, narrow.objects);
  });
}

bool Kinds::PositiveWithin(const RuleClause &narrow,
                           const RuleClause &broad) const {
  return words_.IsVerbKindOf(narrow.verb, broad.verb) &&
         narrow.subjects.empty() == broad.subjects.empty() &&
         EachCovered(broad.subjects, narrow.subjects) &&
         ObjectsCovered(narrow, broad) &&
         absl::c_all_of(broad.states,
                        [&](const std::string &state) {
                          return absl::c_linear_search(narrow.states, state);
                        }) &&
         absl::c_all_of(broad.phrases, [&](const RulePhrase &phrase) {
           return absl::c_any_of(narrow.phrases, [&](const RulePhrase &other) {
             return PhraseWithin(other, phrase);
           });
         });
}

bool Kinds::ClauseWithin(const RuleClause &narrow,
                         const RuleClause &broad) const {
  if (narrow.text == broad.text) return true;
  bool denied = IsDenial(narrow);
  if (denied != IsDenial(broad) || narrow.only || broad.only) return false;
  // Who does not do the broader thing does not do the narrower one, so a denial
  // is narrower the other way round.
  const RuleClause &small = denied ? broad : narrow;
  const RuleClause &large = denied ? narrow : broad;
  return PositiveWithin(small, large);
}

bool Kinds::PhraseWithin(const RulePhrase &narrow,
                         const RulePhrase &broad) const {
  if (narrow.text == broad.text) return true;
  if (narrow.preposition != broad.preposition || narrow.nouns.empty() ||
      narrow.all || broad.all ||
      absl::StartsWith(narrow.preposition, "only ") ||
      absl::c_linear_search(kExcluding, narrow.preposition)) {
    return false;
  }
  return absl::c_all_of(narrow.nouns, [&](const RuleNoun &noun) {
    return absl::c_any_of(broad.nouns, [&](const RuleNoun &other) {
      return NounWithin(noun, other);
    });
  });
}
// NOLINTEND(misc-no-recursion)

bool Kinds::NounsApart(const RuleNoun &first, const RuleNoun &second) const {
  if (first.term != second.term) return false;
  auto apart = [&](absl::Span<const RuleNoun> one,
                   absl::Span<const RuleNoun> other) {
    return !one.empty() && !other.empty() &&
           absl::c_all_of(one, [&](const RuleNoun &noun) {
             return absl::c_none_of(other, [&](const RuleNoun &also) {
               return MayBeOne(noun.term, also.term);
             });
           });
  };
  if (apart(first.of, second.of)) return true;
  return absl::c_any_of(first.phrases, [&](const RulePhrase &one) {
    return one.preposition == "over" &&
           absl::c_any_of(second.phrases, [&](const RulePhrase &other) {
             return other.preposition == "over" &&
                    apart(one.nouns, other.nouns);
           });
  });
}

bool Kinds::NounsOpposed(const RuleNoun &first, const RuleNoun &second) const {
  if (NounsApart(first, second)) return true;
  if (first.that.empty() || second.that.empty() || !IsStructured(first) ||
      !IsStructured(second) ||
      (!IsKind(first.term, second.term) && !IsKind(second.term, first.term))) {
    return false;
  }
  const RuleClause &one = first.that[0];
  const RuleClause &other = second.that[0];
  if (!SameRest(one, other)) return false;
  bool denied_differs = IsDenial(one) != IsDenial(other);
  if (one.verb == other.verb) return denied_differs;
  bool negates = words_.Negates(one.verb) == other.verb ||
                 words_.Negates(other.verb) == one.verb;
  return negates && !denied_differs;
}

bool Kinds::PhrasesOpposed(const RulePhrase &first,
                           const RulePhrase &second) const {
  bool first_has = first.preposition == "with";
  const RulePhrase &with = first_has ? first : second;
  const RulePhrase &without = first_has ? second : first;
  // `without A and B` may be with one of them.
  if (with.preposition != "with" || without.preposition != "without" ||
      without.all) {
    return false;
  }
  // Having a large test is having a test, but not the other way round.
  auto lacked = [&](const RuleNoun &noun) {
    return absl::c_any_of(without.nouns, [&](const RuleNoun &other) {
      return NounWithin(noun, other);
    });
  };
  return with.all ? absl::c_any_of(with.nouns, lacked)
                  : absl::c_all_of(with.nouns, lacked);
}

}  // namespace groundrules
