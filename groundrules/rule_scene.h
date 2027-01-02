// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// A scene: a few things and a few acts, and what is said of them as atoms of a
// question for Z3 (rule_solver.h). An atom is made when first asked for, and
// Close() says how the atoms of one thing stand to each other.
#ifndef GROUNDRULES_RULE_SCENE_H_
#define GROUNDRULES_RULE_SCENE_H_

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/base/attributes.h"
#include "absl/base/nullability.h"
#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/types/span.h"
#include "groundrules/rule_kinds.h"
#include "groundrules/rule_language.h"
#include "groundrules/rule_solver.h"

namespace groundrules {

// Formulas of SMT-LIB, with `true` and `false` left out where they can be.
std::string AllOf(absl::Span<const std::string> formulas);
std::string AnyOf(absl::Span<const std::string> formulas);
std::string NotOf(std::string_view formula);

// Somebody doing something, perhaps to something.
struct SceneAct {
  std::string verb;
  int agent = 0;
  int object = -1;  // none
  // `true` for a given act, else the atom that says it is done.
  std::string present = "true";
};

class Scene {
 public:
  // `kinds` outlives this.
  explicit Scene(const Kinds &kinds ABSL_ATTRIBUTE_LIFETIME_BOUND)
      : kinds_(&kinds) {}

  const Kinds &kinds() const { return *kinds_; }

  // The things there are now are then of no kind, and no qualified noun,
  // narrower than what is known of them: an example says no more than it says.
  // Not so of the nouns `forced`, which a rule may have a thing be.
  void AssumeNoMore(std::vector<RuleNoun> forced) {
    exact_below_ = things();
    forced_ = std::move(forced);
  }
  int AddThing();
  int things() const { return static_cast<int>(things_.size()); }
  // Says as a fact that `thing` is a `noun`.
  void Know(int thing, const RuleNoun &noun);
  // Whether something known of `thing` makes it a `noun`.
  bool CanBe(int thing, const RuleNoun &noun) const;

  // A given act, or one that may be done.
  int AddAct(std::string_view verb, int agent, int object, bool given);
  const std::vector<SceneAct> &acts() const { return acts_; }

  static std::string Thing(int thing);  // the entity of a thing
  static std::string Act(int act);      // the entity of an act

  // The atoms. An `entity` is a thing or an act.
  std::string Is(int thing, const RuleNoun &noun);
  std::string Has(const std::string &entity, const RulePhrase &phrase);
  // A state of the word list, or one of BeforeOrAfter().
  std::string Which(const std::string &entity, std::string_view state);
  // The formula that says the act `first` is done before the act `second`.
  std::string Earlier(int first, int second);
  // The atom that says `clause`, which denies nothing, does not hold.
  std::string Denied(const RuleClause &clause);
  // The clause of each atom of Denied().
  absl::btree_map<std::string, RuleClause> denied() const { return denied_; }
  // Whether Is() was asked of `thing` for `noun`.
  bool Mentions(int thing, const RuleNoun &noun) const;

  void Fact(std::string formula) { Add("", std::move(formula)); }
  // A fact that a clash may name.
  void Add(std::string name, std::string formula);

  // Says how the atoms of each entity stand to each other, until no atom is
  // new. Whether it made one.
  bool Close();

  // The question whether all that was said can hold.
  Question ToQuestion() &&;

 private:
  struct NounAtom {
    RuleNoun noun;
    std::string atom;
  };
  struct PhraseAtom {
    RulePhrase phrase;
    std::string atom;
  };
  // What is said of one entity, and how much of it Close() has seen.
  struct Said {
    std::vector<NounAtom> nouns;
    std::vector<PhraseAtom> phrases;
    size_t nouns_closed = 0;
    size_t phrases_closed = 0;
  };

  std::string NewAtom();
  std::string AtomOf(Said &said, const RuleNoun &noun);
  void CloseNouns(const std::string &entity);
  void CloseKinds(int thing, const NounAtom &first, const NounAtom &second);
  void CloseNounPair(int thing, const NounAtom &first, const NounAtom &second);
  // Whether `noun` says more of `thing` than what is known of it.
  bool Beyond(int thing, const RuleNoun &noun) const;
  void ClosePhrases(Said &said);
  void Implies(const std::string &from, const std::string &to);

  const Kinds *absl_nonnull kinds_;
  // The nouns known of each thing.
  std::vector<std::vector<RuleNoun>> things_;
  std::vector<SceneAct> acts_;
  std::vector<std::string> atoms_;
  absl::btree_set<std::string> times_;
  absl::btree_map<std::string, std::string> states_;
  absl::btree_map<std::string, RuleClause> denied_;
  absl::btree_map<std::string, std::string> denied_atoms_;
  absl::btree_map<std::string, Said> said_;
  std::vector<Assertion> assertions_;
  int exact_below_ = 0;
  std::vector<RuleNoun> forced_;
};

}  // namespace groundrules

#endif  // GROUNDRULES_RULE_SCENE_H_
