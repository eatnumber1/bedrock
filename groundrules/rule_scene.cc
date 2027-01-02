// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "groundrules/rule_scene.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/strings/strip.h"
#include "absl/types/span.h"
#include "groundrules/rule_kinds.h"
#include "groundrules/rule_language.h"
#include "groundrules/rule_solver.h"

namespace groundrules {
namespace {

// `(op f...)` of the formulas that are not `unit`, or `other` if one is.
std::string Join(std::string_view op, std::string_view unit,
                 std::string_view other,
                 absl::Span<const std::string> formulas) {
  std::vector<std::string_view> left;
  for (const std::string &formula : formulas) {
    if (formula == other) return std::string(other);
    if (formula != unit) left.push_back(formula);
  }
  if (left.empty()) return std::string(unit);
  if (left.size() == 1) return std::string(left.front());
  return absl::StrCat("(", op, " ", absl::StrJoin(left, " "), ")");
}

std::string Key(const RuleNoun &noun) {
  return absl::StrCat(noun.term, "|", noun.qualifier);
}

RuleNoun Bare(std::string_view term) {
  RuleNoun noun;
  noun.term = std::string(term);
  return noun;
}

}  // namespace

std::string AllOf(absl::Span<const std::string> formulas) {
  return Join("and", "true", "false", formulas);
}

std::string AnyOf(absl::Span<const std::string> formulas) {
  return Join("or", "false", "true", formulas);
}

std::string NotOf(std::string_view formula) {
  if (formula == "true") return "false";
  if (formula == "false") return "true";
  return absl::StrCat("(not ", formula, ")");
}

int Scene::AddThing() {
  things_.emplace_back();
  return things() - 1;
}

void Scene::Know(int thing, const RuleNoun &noun) {
  things_[static_cast<size_t>(thing)].push_back(noun);
  Fact(Is(thing, noun));
}

bool Scene::CanBe(int thing, const RuleNoun &noun) const {
  return absl::c_any_of(
      things_[static_cast<size_t>(thing)],
      [&](const RuleNoun &known) { return kinds_->NounWithin(known, noun); });
}

std::string Scene::NewAtom() {
  atoms_.push_back(absl::StrCat("a", atoms_.size()));
  return atoms_.back();
}

int Scene::AddAct(std::string_view verb, int agent, int object, bool given) {
  SceneAct act{.verb = std::string(verb), .agent = agent, .object = object};
  if (!given) act.present = NewAtom();
  acts_.push_back(std::move(act));
  return static_cast<int>(acts_.size()) - 1;
}

std::string Scene::Thing(int thing) { return absl::StrCat("t", thing); }

std::string Scene::Act(int act) { return absl::StrCat("e", act); }

std::string Scene::AtomOf(Said &said, const RuleNoun &noun) {
  std::string key = Key(noun);
  for (const NounAtom &atom : said.nouns) {
    if (Key(atom.noun) == key) return atom.atom;
  }
  std::string atom = NewAtom();
  said.nouns.push_back({.noun = noun, .atom = atom});
  return atom;
}

std::string Scene::Is(int thing, const RuleNoun &noun) {
  Said &said = said_[Thing(thing)];
  if (noun.qualifier.empty()) return AtomOf(said, noun);
  // A qualified noun is its term too.
  std::string term = AtomOf(said, Bare(noun.term));
  size_t before = atoms_.size();
  std::string atom = AtomOf(said, noun);
  if (atoms_.size() != before) Implies(atom, term);
  return atom;
}

bool Scene::Mentions(int thing, const RuleNoun &noun) const {
  auto said = said_.find(Thing(thing));
  if (said == said_.end()) return false;
  return absl::c_any_of(said->second.nouns, [&](const NounAtom &atom) {
    return Key(atom.noun) == Key(noun);
  });
}

std::string Scene::Has(const std::string &entity, const RulePhrase &phrase) {
  Said &said = said_[entity];
  for (const PhraseAtom &atom : said.phrases) {
    if (atom.phrase.text == phrase.text) return atom.atom;
  }
  std::string atom = NewAtom();
  said.phrases.push_back({.phrase = phrase, .atom = atom});
  return atom;
}

std::string Scene::Which(const std::string &entity, std::string_view state) {
  // What is done after a thing is not done before it. What a state of the word
  // list negates is a state that negates none.
  std::optional<std::string> denied = kinds_->words().NegatesState(state);
  if (std::string_view what = state; absl::ConsumePrefix(&what, "after ")) {
    denied = absl::StrCat("before ", what);
  }
  std::string &atom =
      states_[absl::StrCat(entity, "|", denied.value_or(std::string(state)))];
  if (atom.empty()) atom = NewAtom();
  return denied.has_value() ? NotOf(atom) : atom;
}

std::string Scene::Earlier(int first, int second) {
  auto time = [&](int act) {
    return *times_.insert(absl::StrCat("time", act)).first;
  };
  return absl::StrCat("(< ", time(first), " ", time(second), ")");
}

std::string Scene::Denied(const RuleClause &clause) {
  std::string &atom = denied_atoms_[clause.text];
  if (atom.empty()) {
    atom = NewAtom();
    denied_.emplace(atom, clause);
  }
  return atom;
}

void Scene::Add(std::string name, std::string formula) {
  if (formula == "true") return;
  assertions_.push_back(
      {.name = std::move(name), .formula = std::move(formula)});
}

void Scene::Implies(const std::string &from, const std::string &to) {
  Fact(absl::StrCat("(=> ", from, " ", to, ")"));
}

void Scene::CloseKinds(int thing, const NounAtom &first,
                       const NounAtom &second) {
  std::optional<std::vector<std::string>> common =
      kinds_->CommonKinds(first.noun.term, second.noun.term);
  if (!common.has_value()) return;
  std::vector<std::string> either;
  either.reserve(common->size());
  for (const std::string &term : *common) {
    either.push_back(Is(thing, Bare(term)));
  }
  Fact(AnyOf({NotOf(first.atom), NotOf(second.atom), AnyOf(either)}));
}

void Scene::CloseNounPair(int thing, const NounAtom &first,
                          const NounAtom &second) {
  bool under = kinds_->NounWithin(first.noun, second.noun);
  bool over = kinds_->NounWithin(second.noun, first.noun);
  if (under) Implies(first.atom, second.atom);
  if (over) Implies(second.atom, first.atom);
  if (kinds_->NounsOpposed(first.noun, second.noun)) {
    Fact(NotOf(AllOf({first.atom, second.atom})));
  }
  if (!under && !over && first.noun.qualifier.empty() &&
      second.noun.qualifier.empty()) {
    CloseKinds(thing, first, second);
  }
}

bool Scene::Beyond(int thing, const RuleNoun &noun) const {
  const std::vector<RuleNoun> &known = things_[static_cast<size_t>(thing)];
  bool forced = absl::c_any_of(
      forced_, [&](const RuleNoun &other) { return Key(other) == Key(noun); });
  return !forced && !CanBe(thing, noun) &&
         absl::c_any_of(known, [&](const RuleNoun &broad) {
           return kinds_->IsKind(noun.term, broad.term);
         });
}

void Scene::CloseNouns(const std::string &entity) {
  Said &said = said_[entity];
  if (said.nouns.empty()) return;
  // The thing of an entity `t<number>`.
  int thing = 0;
  while (Thing(thing) != entity) ++thing;
  // Indices, and copies: a pair may make atoms, which grows the list.
  while (said.nouns_closed < said.nouns.size()) {
    NounAtom next = said.nouns[said.nouns_closed];
    if (thing < exact_below_ && Beyond(thing, next.noun)) {
      Fact(NotOf(next.atom));
    }
    for (size_t i = 0; i < said.nouns_closed; ++i) {
      NounAtom earlier = said.nouns[i];
      CloseNounPair(thing, earlier, next);
    }
    ++said.nouns_closed;
  }
}

void Scene::ClosePhrases(Said &said) {
  for (; said.phrases_closed < said.phrases.size(); ++said.phrases_closed) {
    const PhraseAtom &next = said.phrases[said.phrases_closed];
    for (size_t i = 0; i < said.phrases_closed; ++i) {
      const PhraseAtom &earlier = said.phrases[i];
      if (kinds_->PhraseWithin(earlier.phrase, next.phrase)) {
        Implies(earlier.atom, next.atom);
      }
      if (kinds_->PhraseWithin(next.phrase, earlier.phrase)) {
        Implies(next.atom, earlier.atom);
      }
      if (kinds_->PhrasesOpposed(earlier.phrase, next.phrase)) {
        Fact(NotOf(AllOf({earlier.atom, next.atom})));
      }
    }
  }
}

bool Scene::Close() {
  size_t before = atoms_.size();
  for (auto &[entity, said] : said_) {
    CloseNouns(entity);
    ClosePhrases(said);
  }
  return atoms_.size() != before;
}

Question Scene::ToQuestion() && {
  return {.atoms = std::move(atoms_),
          .times = {times_.begin(), times_.end()},
          .assertions = std::move(assertions_)};
}

}  // namespace groundrules
