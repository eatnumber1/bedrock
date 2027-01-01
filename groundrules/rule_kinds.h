// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What the words of the rules say of each other, by their structure: which
// nouns, phrases and clauses are narrower than which, and which exclude each
// other. The word list gives the kinds, and so does each definition `A is B`.
#ifndef GROUNDRULES_RULE_KINDS_H_
#define GROUNDRULES_RULE_KINDS_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/base/attributes.h"
#include "absl/base/thread_annotations.h"
#include "absl/container/btree_set.h"
#include "absl/container/flat_hash_map.h"
#include "absl/functional/function_ref.h"
#include "absl/synchronization/mutex.h"
#include "absl/types/span.h"
#include "bedrock/not_held.h"
#include "groundrules/rule_language.h"

namespace groundrules {

// The annotations below name `!mutex_`.
using ::bedrock::operator!;

// What took long to find, by what it was asked of. Threads share it.
class SharedCache {
 public:
  using Value = std::optional<std::vector<std::string>>;
  // The value of `key`, which `find` gives the first time. It stays where it
  // is. `find` runs with no lock: two threads may both run it.
  const Value &Of(const std::string &key, absl::FunctionRef<Value()> find)
      ABSL_EXCLUSIVE_LOCKS_REQUIRED(!mutex_);

 private:
  absl::Mutex mutex_;
  absl::flat_hash_map<std::string, std::unique_ptr<Value>> values_
      ABSL_GUARDED_BY(mutex_);
};

class Kinds {
 public:
  using Terms = std::vector<std::pair<std::string, std::string>>;

  // `words` outlives this. Each of `defined` is a term that is a kind of
  // another by a definition. The terms of each of `overlapping` are ones that a
  // rule says one thing is both of: `A tool must be a Bazel target.`
  Kinds(const WordList &words ABSL_ATTRIBUTE_LIFETIME_BOUND, Terms defined,
        Terms overlapping);

  const WordList &words() const { return words_; }
  // Whether each `narrow` is a `broad`.
  bool IsKind(std::string_view narrow, std::string_view broad) const;
  // Whether one thing may be both: one is a kind of the other, or a term of the
  // list is a kind of both, or nothing is said of the two.
  bool MayBeOne(std::string_view first, std::string_view second) const;
  // The broadest terms that are kinds of both, none if no thing is both.
  // nullopt if nothing says whether one is: both end in one term, one is a name
  // in backticks, or they overlap.
  std::optional<std::vector<std::string>> CommonKinds(
      std::string_view first, std::string_view second) const;

  // Whether each thing `narrow` names is one that `broad` names.
  bool NounWithin(const RuleNoun &narrow, const RuleNoun &broad) const;
  // Whether no thing is both: the two say `that does X` and `that does not`,
  // or they are of, or over, things that cannot be one.
  bool NounsOpposed(const RuleNoun &first, const RuleNoun &second) const;
  // Whether what is done as `narrow` says is done as `broad` says.
  bool PhraseWithin(const RulePhrase &narrow, const RulePhrase &broad) const;
  // Whether nothing is done both `with X` and `without X`.
  bool PhrasesOpposed(const RulePhrase &first, const RulePhrase &second) const;
  // Whether whoever does `narrow` does `broad`.
  bool ClauseWithin(const RuleClause &narrow, const RuleClause &broad) const;

 private:
  // The terms of the list that `term` is or ends with.
  std::vector<std::string_view> Ends(std::string_view term) const;
  bool ShareAnEnd(std::string_view first, std::string_view second) const;
  // Whether one is a kind of the other, or a term of the list is of both.
  bool Meet(std::string_view first, std::string_view second) const;
  bool Overlap(std::string_view first, std::string_view second) const;
  // The terms of the list that are kinds of `term`.
  const SharedCache::Value &Below(std::string_view term) const;
  // CommonKinds(), not yet cached.
  std::optional<std::vector<std::string>> FindCommon(
      std::string_view first, std::string_view second) const;
  // Whether the two are of, or over, things that cannot be one.
  bool NounsApart(const RuleNoun &first, const RuleNoun &second) const;
  bool PositiveWithin(const RuleClause &narrow, const RuleClause &broad) const;
  bool EachCovered(absl::Span<const RuleNoun> broad,
                   absl::Span<const RuleNoun> narrow) const;
  bool ObjectsCovered(const RuleClause &narrow, const RuleClause &broad) const;

  const WordList &words_;
  Terms defined_;
  absl::btree_set<std::pair<std::string, std::string>> overlapping_;
  std::vector<std::string> terms_;
  // Of Below() and CommonKinds(): finding the kinds of both walks every term.
  mutable SharedCache cache_;
};

// Whether `clause` denies: `does not`, or `no` before one of its nouns.
bool IsDenial(const RuleClause &clause);

}  // namespace groundrules

#endif  // GROUNDRULES_RULE_KINDS_H_
