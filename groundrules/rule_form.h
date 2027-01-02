// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// A sentence of a rule as the questions of rule_logic.h read it.
#ifndef GROUNDRULES_RULE_FORM_H_
#define GROUNDRULES_RULE_FORM_H_

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/statusor.h"
#include "groundrules/rule_language.h"

namespace groundrules {

// What a clause says, with its denial taken out of its words.
struct ClauseForm {
  // Its verb negates no other, and none of its nouns has `no`.
  RuleClause clause{};
  bool denied = false;
};

// An error is InvalidArgument and says why no question can read the clause.
absl::StatusOr<ClauseForm> FormOfClause(const RuleClause &clause,
                                        const WordList &words);

struct RuleForm {
  size_t rule = 0;  // the index of its sentence
  RuleModal modal = RuleModal::kMust;
  std::optional<ClauseForm> when{};
  std::vector<RuleNoun> subjects{};
  std::vector<std::string> verbs{};  // none negates another
  // The objects, as groups: a duty is done for each group, with one object of
  // the group. A ban is of each object by itself.
  std::vector<std::vector<RuleNoun>> objects{};
  // The phrases of each reading of the sentence: a ban with `with A or B` has
  // one with each. `only P` is here as P.
  std::vector<std::vector<RulePhrase>> readings{};
  std::vector<RulePhrase> only{};     // each P of an `only P`
  std::vector<RuleNoun> instead{};    // each Y of an `instead of Y`
  // No `first`: of order, only that an act is before or after what a condition
  // says is read, as a state (BeforeOrAfter()).
  std::vector<std::string> states{};
  bool before = false;  // `when` is what the rule is to be kept before

  // Whether it says that something must be done: a duty with `only` says only
  // how.
  bool IsDuty() const;
  // Whether it says of some act that it must not be done.
  bool IsBan() const;
  // `must not`, `should not` and `Only`.
  bool Forbids() const;
};

// The state of an act that is done `word` (`before` or `after`) what `clause`
// says. Scene::Which() knows that no act is both.
std::string BeforeOrAfter(std::string_view word, const ClauseForm &clause);

// An error is InvalidArgument and says why no question can read the sentence,
// which is no definition.
absl::StatusOr<RuleForm> FormOfRule(const RuleSentence &sentence,
                                    const WordList &words);

// `A is B`, or `A is not B`.
struct Definition {
  size_t rule = 0;
  RuleNoun narrow{};
  RuleNoun broad{};
  bool negated = false;
};

// As FormOfRule(), for a sentence whose modal is kIs.
absl::StatusOr<Definition> FormOfDefinition(const RuleSentence &sentence);

}  // namespace groundrules

#endif  // GROUNDRULES_RULE_FORM_H_
