// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "groundrules/rule_form.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/strip.h"
#include "bedrock/status.h"
#include "groundrules/rule_kinds.h"
#include "groundrules/rule_language.h"

namespace groundrules {
namespace {

absl::Status NotRead(std::string_view why) {
  return bedrock::InvalidArgumentErrorBuilder() << why;
}

std::string TextOf(std::string_view preposition, const RuleNoun &noun) {
  return absl::StrCat(preposition, " ", noun.term,
                      noun.qualifier.empty() ? "" : " ", noun.qualifier);
}

// P of `only P`.
RulePhrase Positive(const RulePhrase &only) {
  RulePhrase phrase = only;
  std::string_view preposition = only.preposition;
  std::string_view text = only.text;
  absl::ConsumePrefix(&preposition, "only ");
  absl::ConsumePrefix(&text, "only ");
  phrase.preposition = std::string(preposition);
  phrase.text = std::string(text);
  return phrase;
}

void AddPhrase(const RulePhrase &phrase,
               std::vector<std::vector<RulePhrase>> &readings) {
  for (std::vector<RulePhrase> &reading : readings) reading.push_back(phrase);
}

// One reading for each noun of `phrase` with each reading there was.
void SplitPhrase(const RulePhrase &phrase,
                 std::vector<std::vector<RulePhrase>> &readings) {
  std::vector<std::vector<RulePhrase>> split;
  for (const RuleNoun &noun : phrase.nouns) {
    for (std::vector<RulePhrase> reading : readings) {
      reading.push_back({.preposition = phrase.preposition,
                         .nouns = {noun},
                         .text = TextOf(phrase.preposition, noun)});
      split.push_back(std::move(reading));
    }
  }
  readings = std::move(split);
}

void ReadPhrases(const RuleSentence &sentence, RuleForm &form) {
  form.readings = {{}};
  for (const RulePhrase &phrase : sentence.phrases) {
    if (phrase.preposition == "instead of") {
      form.instead.insert(form.instead.end(), phrase.nouns.begin(),
                          phrase.nouns.end());
    } else if (absl::StartsWith(phrase.preposition, "only ")) {
      form.only.push_back(Positive(phrase));
      AddPhrase(form.only.back(), form.readings);
    } else if (form.Forbids() && !phrase.all && phrase.nouns.size() > 1) {
      SplitPhrase(phrase, form.readings);
    } else {
      AddPhrase(phrase, form.readings);
    }
  }
}

// Of `must`, `should` and their `not`.
RuleModal Flipped(RuleModal modal) {
  if (modal == RuleModal::kMust) return RuleModal::kMustNot;
  if (modal == RuleModal::kMustNot) return RuleModal::kMust;
  if (modal == RuleModal::kShould) return RuleModal::kShouldNot;
  return RuleModal::kShould;
}

// `must lack` is read as `must not have`.
absl::Status ReadVerbs(const RuleSentence &sentence, const WordList &words,
                       RuleForm &form) {
  size_t negating = 0;
  for (const std::string &verb : sentence.verbs) {
    std::optional<std::string> negated = words.Negates(verb);
    if (negated.has_value()) ++negating;
    form.verbs.push_back(negated.value_or(verb));
  }
  if (negating == 0) return absl::OkStatus();
  if (negating != sentence.verbs.size()) {
    return NotRead(
        "a verb that negates another stands beside one that does not");
  }
  if (sentence.either_object) {
    return NotRead("`or` joins the objects of a verb that negates another");
  }
  if (form.modal == RuleModal::kMay || form.modal == RuleModal::kOnlyMay) {
    return NotRead("a permission not to do a thing");
  }
  form.modal = Flipped(form.modal);
  return absl::OkStatus();
}

void ReadObjects(const RuleSentence &sentence, RuleForm &form) {
  if (sentence.either_object) {
    form.objects = {sentence.objects};
    return;
  }
  for (const RuleNoun &object : sentence.objects) {
    form.objects.push_back({object});
  }
}

absl::Status ReadCondition(const RuleSentence &sentence, const WordList &words,
                           RuleForm &form) {
  if (sentence.when.empty()) return absl::OkStatus();
  ASSIGN_OR_RETURN(form.when, FormOfClause(sentence.when.front(), words));
  const RuleClause &clause = form.when->clause;
  if (clause.objects.size() > 1 && !clause.either_object) {
    return NotRead("`and` joins the objects of its condition");
  }
  return absl::OkStatus();
}

absl::Status EitherOther() { return NotRead("`or` joins more than objects"); }

// Why no question can read `clause`, if none can.
absl::Status CheckClause(const RuleClause &clause, const WordList &words) {
  if (clause.only) {
    return NotRead("`only` stands before the subject of a clause");
  }
  if (clause.either_other) return EitherOther();
  auto none = [](const RuleNoun &noun) { return noun.none; };
  auto denied_nouns = absl::c_count_if(clause.subjects, none) +
                      absl::c_count_if(clause.objects, none);
  bool denied_verb = clause.negated || words.Negates(clause.verb).has_value();
  if (denied_nouns + (denied_verb ? 1 : 0) > 1) {
    return NotRead("a clause denies twice");
  }
  if (clause.verb == "be" && clause.objects.size() > 1) {
    return NotRead("a clause says of one thing that it is of two kinds");
  }
  return absl::OkStatus();
}

}  // namespace

bool RuleForm::Forbids() const {
  return modal == RuleModal::kMustNot || modal == RuleModal::kShouldNot ||
         modal == RuleModal::kOnlyMay;
}

bool RuleForm::IsDuty() const {
  return (modal == RuleModal::kMust || modal == RuleModal::kShould) &&
         only.empty();
}

bool RuleForm::IsBan() const {
  return Forbids() || !only.empty() ||
         (!instead.empty() && IsDuty() && !objects.empty());
}

absl::StatusOr<ClauseForm> FormOfClause(const RuleClause &clause,
                                        const WordList &words) {
  RETURN_IF_ERROR(CheckClause(clause, words));
  ClauseForm form{.clause = clause, .denied = IsDenial(clause)};
  if (std::optional<std::string> negated = words.Negates(clause.verb);
      negated.has_value()) {
    form.clause.verb = *std::move(negated);
    form.denied = !form.denied;
  }
  if (form.denied && clause.objects.size() > 1) {
    return NotRead("a clause denies more than one thing");
  }
  form.clause.negated = false;
  for (RuleNoun &noun : form.clause.subjects) noun.none = false;
  for (RuleNoun &noun : form.clause.objects) noun.none = false;
  return form;
}

std::string BeforeOrAfter(std::string_view word, const ClauseForm &clause) {
  std::string state = absl::StrCat(word, " ", clause.denied ? "no " : "",
                                   clause.clause.verb);
  for (const std::vector<RuleNoun> *nouns :
       {&clause.clause.subjects, &clause.clause.objects}) {
    for (const RuleNoun &noun : *nouns) {
      absl::StrAppend(&state, " | ", noun.term, " ", noun.qualifier);
    }
  }
  for (const std::string &other : clause.clause.states) {
    absl::StrAppend(&state, " | ", other);
  }
  for (const RulePhrase &phrase : clause.clause.phrases) {
    absl::StrAppend(&state, " | ", phrase.text);
  }
  return state;
}

absl::StatusOr<RuleForm> FormOfRule(const RuleSentence &sentence,
                                    const WordList &words) {
  if (sentence.either_subject && sentence.modal != RuleModal::kMustNot &&
      sentence.modal != RuleModal::kShouldNot &&
      sentence.modal != RuleModal::kOnlyMay) {
    return NotRead("`or` gives it to one of several subjects");
  }
  if (sentence.either_other) return EitherOther();
  RuleForm form{.modal = sentence.modal, .subjects = sentence.subjects};
  RETURN_IF_ERROR(ReadVerbs(sentence, words, form));
  RETURN_IF_ERROR(ReadCondition(sentence, words, form));
  ReadObjects(sentence, form);
  ReadPhrases(sentence, form);
  for (const std::string &state : sentence.states) {
    if (state != "first") form.states.push_back(state);
  }
  if (form.when.has_value() && sentence.condition_word != "when") {
    form.states.push_back(BeforeOrAfter(sentence.condition_word, *form.when));
    form.before = sentence.condition_word == "before";
  }
  return form;
}

absl::StatusOr<Definition> FormOfDefinition(const RuleSentence &sentence) {
  if (!sentence.when.empty() || sentence.subjects.size() != 1 ||
      sentence.objects.size() != 1 || !sentence.phrases.empty() ||
      !sentence.states.empty()) {
    return NotRead("a sentence with `is` that is not `A is B`");
  }
  return Definition{.narrow = sentence.subjects.front(),
                    .broad = sentence.objects.front(),
                    .negated = sentence.negated};
}

}  // namespace groundrules
