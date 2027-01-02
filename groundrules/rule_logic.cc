// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "groundrules/rule_logic.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/attributes.h"
#include "absl/container/btree_set.h"
#include "absl/container/fixed_array.h"
#include "absl/functional/function_ref.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/types/optional_ref.h"
#include "absl/types/span.h"
#include "bedrock/status.h"
#include "groundrules/rule_examples.h"
#include "groundrules/rule_expand.h"
#include "groundrules/rule_form.h"
#include "groundrules/rule_kinds.h"
#include "groundrules/rule_language.h"
#include "groundrules/rule_parallel.h"
#include "groundrules/rule_rings.h"
#include "groundrules/rule_scene.h"
#include "groundrules/rule_solver.h"

namespace groundrules {
namespace {

std::string Named(const RuleNoun &noun) {
  return absl::StrCat(noun.term, noun.qualifier.empty() ? "" : " ",
                      noun.qualifier);
}

std::vector<RuleNoun> Flat(const std::vector<std::vector<RuleNoun>> &groups) {
  std::vector<RuleNoun> nouns;
  for (const std::vector<RuleNoun> &group : groups) {
    nouns.insert(nouns.end(), group.begin(), group.end());
  }
  return nouns;
}

// `nouns`, or one absent noun if there is none.
std::vector<std::optional<RuleNoun>> OrNone(
    const std::vector<RuleNoun> &nouns) {
  if (nouns.empty()) return {std::nullopt};
  return {nouns.begin(), nouns.end()};
}

// Why no question reads `sentence`, or its form, added to one of the two.
absl::Status ReadSentence(const RuleSentence &sentence, const WordList &words,
                          size_t rule, std::vector<RuleForm> &forms,
                          std::vector<Definition> &definitions) {
  if (sentence.modal == RuleModal::kIs) {
    ASSIGN_OR_RETURN(Definition definition, FormOfDefinition(sentence));
    definition.rule = rule;
    definitions.push_back(std::move(definition));
    return absl::OkStatus();
  }
  ASSIGN_OR_RETURN(RuleForm form, FormOfRule(sentence, words));
  form.rule = rule;
  forms.push_back(std::move(form));
  return absl::OkStatus();
}

}  // namespace

// A scene as it is put together: its things, by the term that names each.
class RuleLogic::SceneBuilder {
 public:
  explicit SceneBuilder(const Kinds &kinds ABSL_ATTRIBUTE_LIFETIME_BOUND)
      : scene_(kinds) {}

  Scene &scene() ABSL_ATTRIBUTE_LIFETIME_BOUND { return scene_; }
  std::string words() const { return absl::StrJoin(words_, "; "); }
  void Say(std::string words) { words_.push_back(std::move(words)); }

  // The things after this are of another rule, and one of them may be an
  // earlier thing of a related term: first its `subjects`, as the two rules are
  // asked about what both say of one thing.
  void NextRule(absl::Span<const RuleNoun> subjects) {
    earlier_ = roles_.size();
    for (const RuleNoun &subject : subjects) Thing(subject, /*object=*/false);
  }

  // The thing that the term of `noun` names, new if there is none. `object`
  // says what it is in its rule: a subject of one rule is not taken for an
  // object of another.
  int Thing(const RuleNoun &noun, bool object) {
    int thing = Find(noun, object);
    if (thing < 0) {
      thing = scene_.AddThing();
      roles_.push_back({.terms = {noun.term}, .object = object});
    }
    std::vector<std::string> &terms = roles_[static_cast<size_t>(thing)].terms;
    if (!absl::c_linear_search(terms, noun.term)) terms.push_back(noun.term);
    scene_.Know(thing, noun);
    return thing;
  }

  // A thing that no term names: its name is none.
  int Unnamed() {
    roles_.push_back({.terms = {""}, .object = false});
    return scene_.AddThing();
  }

  // Whether a thing is named by `term`.
  bool Names(std::string_view term) const {
    return absl::c_any_of(roles_, [&](const Role &role) {
      return absl::c_linear_search(role.terms, term);
    });
  }

  // The thing that `noun` names if the condition bound its term, else any.
  Slot SlotIn(absl::optional_ref<const ClauseForm> when, const RuleNoun &noun) {
    if (noun.qualifier.empty() && when.has_value() && !when->denied) {
      for (const std::vector<RuleNoun> *nouns :
           {&when->clause.subjects, &when->clause.objects}) {
        for (const RuleNoun &bound : *nouns) {
          if (bound.term == noun.term) {
            return {.thing = Find(bound, /*object=*/false)};
          }
        }
      }
    }
    return {.noun = noun};
  }

  // A given act, with the phrases and states of `pattern`.
  void Given(std::string_view verb, int agent, int object,
             const Pattern &pattern) {
    int act = scene_.AddAct(verb, agent, object, /*given=*/true);
    Facts(Scene::Act(act), pattern);
  }

  void Facts(const std::string &entity, const Pattern &pattern) {
    for (const RulePhrase &phrase : pattern.phrases) {
      scene_.Fact(scene_.Has(entity, phrase));
    }
    for (const std::string &state : pattern.states) {
      scene_.Fact(scene_.Which(entity, state));
    }
  }

  // Makes the condition `when` hold.
  void Condition(absl::optional_ref<const ClauseForm> when) {
    if (!when.has_value()) return;
    const RuleClause &clause = when->clause;
    Say(when->denied ? absl::StrCat("not so that ", clause.text) : clause.text);
    int subject = Thing(clause.subjects.front(), /*object=*/false);
    if (when->denied) {
      for (const RuleNoun &object : clause.objects) Thing(object, true);
      scene_.Fact(scene_.Denied(clause));
    } else if (clause.verb == "be") {
      for (const RuleNoun &object : clause.objects) {
        scene_.Know(subject, object);
      }
      Facts(Scene::Thing(subject), PatternOf(clause));
    } else if (!clause.verb.empty()) {
      int object =
          clause.objects.empty() ? -1 : Thing(clause.objects.front(), true);
      Given(clause.verb, subject, object, PatternOf(clause));
    }
  }

  // Has a thing that `noun` names, if none was made for it.
  void OneOf(const RuleNoun &noun) {
    for (size_t i = 0; i < roles_.size(); ++i) {
      if (absl::c_linear_search(roles_[i].terms, noun.term) &&
          scene_.CanBe(static_cast<int>(i), noun)) {
        return;
      }
    }
    Say(absl::StrCat("there is ", Named(noun)));
    int thing = scene_.AddThing();
    roles_.push_back({.terms = {noun.term}, .object = false});
    scene_.Know(thing, noun);
  }

  // Has the things of the condition `when`, of which it is not said.
  void ThingsOf(const ClauseForm &when) {
    for (const RuleNoun &noun : when.clause.subjects) Thing(noun, false);
    for (const RuleNoun &noun : when.clause.objects) Thing(noun, true);
  }

  void Subjects(absl::Span<const RuleNoun> subjects) {
    for (const RuleNoun &subject : subjects) {
      Say(absl::StrCat("there is ", Named(subject)));
      Thing(subject, /*object=*/false);
    }
  }

 private:
  struct Role {
    std::vector<std::string> terms;  // the first is its name
    bool object;
  };

  int Find(const RuleNoun &noun, bool object) const {
    for (size_t i = 0; i < roles_.size(); ++i) {
      if (absl::c_linear_search(roles_[i].terms, noun.term)) {
        return static_cast<int>(i);
      }
    }
    const Kinds &kinds = scene_.kinds();
    for (size_t i = 0; i < earlier_; ++i) {
      const std::vector<std::string> &terms = roles_[i].terms;
      if (roles_[i].object == object &&
          (kinds.IsKind(terms.front(), noun.term) ||
           kinds.IsKind(noun.term, terms.front())) &&
          absl::c_all_of(terms, [&](const std::string &term) {
            return kinds.MayBeOne(term, noun.term);
          })) {
        return static_cast<int>(i);
      }
    }
    return -1;
  }

  Scene scene_;
  // The role of each thing, by its number: every thing is made by Thing().
  std::vector<Role> roles_;
  size_t earlier_ = 0;
  std::vector<std::string> words_;
};

namespace {

std::vector<std::pair<std::string, std::string>> Defined(
    absl::Span<const Definition> definitions) {
  std::vector<std::pair<std::string, std::string>> defined;
  for (const Definition &definition : definitions) {
    if (!definition.negated && definition.narrow.qualifier.empty()) {
      defined.emplace_back(definition.narrow.term, definition.broad.term);
    }
  }
  return defined;
}

void AddOverlaps(absl::Span<const RuleNoun> subjects,
                 absl::Span<const RuleNoun> objects,
                 Kinds::Terms &overlapping) {
  for (const RuleNoun &subject : subjects) {
    for (const RuleNoun &object : objects) {
      overlapping.emplace_back(subject.term, object.term);
    }
  }
}

// The terms that a rule says one thing is both of, with `be`: a duty, a
// permission or a condition.
Kinds::Terms Overlapping(absl::Span<const RuleForm> forms) {
  Kinds::Terms overlapping;
  for (const RuleForm &form : forms) {
    if (form.when.has_value() && !form.when->denied &&
        form.when->clause.verb == "be") {
      AddOverlaps(form.when->clause.subjects, form.when->clause.objects,
                  overlapping);
    }
    if (form.modal == RuleModal::kMustNot ||
        form.modal == RuleModal::kShouldNot ||
        !absl::c_linear_search(form.verbs, "be")) {
      continue;
    }
    for (const std::vector<RuleNoun> &group : form.objects) {
      AddOverlaps(form.subjects, group, overlapping);
    }
  }
  return overlapping;
}

absl::Status Undecided() {
  return bedrock::InternalErrorBuilder()
         << "Z3 gave no answer, or the scene has too many acts";
}

// A clause of an example for each object that `and` joins in it.
std::vector<RuleClause> EachObject(const RuleClause &clause) {
  if (clause.verb == "be" || clause.objects.size() < 2) return {clause};
  std::vector<RuleClause> each;
  for (const RuleNoun &object : clause.objects) {
    RuleClause one = clause;
    one.objects = {object};
    each.push_back(std::move(one));
    // `A or B` is judged as its first.
    if (clause.either_object) break;
  }
  return each;
}

bool Linked(const LogicRule &first, const LogicRule &second) {
  return first.id == second.id ||
         absl::c_linear_search(first.exception_to, second.id) ||
         absl::c_linear_search(second.exception_to, first.id);
}

}  // namespace

struct RuleLogic::Query {
  Scene scene;
  std::string words{};
  // The rules it is about: their duties are done first.
  std::vector<size_t> about{};
  std::optional<size_t> excluded{};
  // No act of the scene, once the duties are done, fits one of these.
  std::vector<Pattern> none{};
  // Only what may not be done is said, no duty.
  bool bans_only = false;
  // Only the rules of `about` are said (RuleSet::Choice).
  bool about_only = false;
};

struct RuleLogic::Job {
  Query query;
  std::optional<Query> base{};  // of a permission, where `query` has its act
};

struct RuleLogic::Outcome {
  Finding::Kind kind{};
  std::string words{};
  std::vector<size_t> rules{};
};

struct RuleLogic::Judged {
  Query without;  // the scene
  Query with;     // and the last clause
  Query unkept;   // and no act that does it
  bool denied = false;
};

RuleLogic::Sentences RuleLogic::Read(absl::Span<const LogicRule> rules,
                                     const WordList &words) {
  Sentences read;
  for (size_t i = 0; i < rules.size(); ++i) {
    const RuleSentence &sentence = rules[i].sentence;
    absl::Status status =
        ReadSentence(sentence, words, i, read.forms, read.definitions);
    if (!status.ok()) {
      read.not_read.push_back(absl::StrCat(
          rules[i].id, ": ", sentence.text, ": ",
          status.ToString(absl::StatusToStringMode::kWithNoExtraData)));
    }
  }
  return read;
}

RuleLogic::RuleLogic(absl::Span<const LogicRule> rules, const WordList &words,
                     RuleSolver &solver, int threads)
    : rules_(rules),
      solver_(solver),
      read_(Read(rules, words)),
      kinds_(words, Defined(read_.definitions), Overlapping(read_.forms)),
      set_(read_.forms, read_.definitions, kinds_,
           [rules](size_t first, size_t second) {
             return Linked(rules[first], rules[second]);
           }),
      threads_(threads) {}

std::string RuleLogic::Cite(size_t rule) const {
  return absl::StrCat(rules_[rule].id, ": ", rules_[rule].sentence.text);
}

std::vector<std::string> RuleLogic::CiteAll(
    absl::Span<const size_t> rules) const {
  std::vector<std::string> cited;
  cited.reserve(rules.size());
  for (size_t rule : rules) cited.push_back(Cite(rule));
  return cited;
}

void RuleLogic::Report(Finding::Kind kind, const std::string &scene,
                       const std::vector<size_t> &rules,
                       Findings &findings) const {
  std::vector<size_t> set = rules;
  absl::c_sort(set);
  if (!findings.seen.emplace(kind, std::move(set)).second) return;
  findings.found.push_back(
      {.kind = kind, .scene = scene, .rules = CiteAll(rules)});
}

// The question that `query` asks. The scene that it is made of ends here: it is
// far larger, and Z3 may take long.
Question RuleLogic::Asked(const Query &query, bool &whole) const {
  Scene scene = query.scene;
  whole = set_.Expand(scene,
                      {.excluded = query.excluded,
                       .first = query.about,
                       .bans_only = query.bans_only,
                       .first_only = query.about_only},
                      [&query](Scene &expanded) {
                        for (const Pattern &pattern : query.none) {
                          expanded.Fact(NoneFits(expanded, pattern));
                        }
                      });
  return std::move(scene).ToQuestion();
}

absl::StatusOr<std::optional<RuleLogic::Answer>> RuleLogic::Decide(
    const Query &query) const {
  bool expanded = false;
  Question question = Asked(query, expanded);
  ASSIGN_OR_RETURN(SolverAnswer with, solver_.Ask(question));
  Answer answer{.possible = with.possible};
  if (with.possible == Possible::kYes && !expanded) {
    answer.possible = Possible::kUnknown;
  }
  if (with.possible != Possible::kNo) return answer;
  std::erase_if(question.assertions, [](const Assertion &assertion) {
    return !assertion.name.empty();
  });
  ASSIGN_OR_RETURN(SolverAnswer without, solver_.Ask(question));
  if (without.possible == Possible::kNo) return std::nullopt;
  if (without.possible == Possible::kUnknown) {
    return Answer{.possible = Possible::kUnknown};
  }
  absl::btree_set<size_t> rules;
  for (const std::string &name : with.clash) {
    rules.insert(RuleSet::RuleOf(name));
  }
  answer.rules.assign(rules.begin(), rules.end());
  return answer;
}

// What keeps the condition `when` of `form` from holding, if something does:
// the other rules. First their bans alone are asked, which say it in fewer
// rules. The duties may contradict each other whether it holds or not, which
// other questions find: so they are asked of its things without it too.
absl::StatusOr<std::optional<RuleLogic::Answer>> RuleLogic::Unmet(
    const RuleForm &form, const ClauseForm &when, std::string &words) const {
  SceneBuilder builder(kinds_);
  builder.Condition(when);
  SceneBuilder without(kinds_);
  without.ThingsOf(when);
  // Of `Only S`, S is who may, not who the scene has.
  if (form.modal != RuleModal::kOnlyMay) {
    builder.Subjects(form.subjects);
    without.Subjects(form.subjects);
  }
  words = builder.words();
  Query query{.scene = builder.scene(),
              .about = {form.rule},
              .excluded = form.rule,
              .bans_only = true};
  ASSIGN_OR_RETURN(std::optional<Answer> answer, Decide(query));
  if (!answer.has_value() || answer->possible != Possible::kYes) return answer;
  query.bans_only = false;
  return Forced({.scene = without.scene(),
                 .about = {form.rule},
                 .excluded = form.rule},
                query);
}

absl::StatusOr<std::optional<RuleLogic::Outcome>> RuleLogic::ForbiddenCondition(
    const std::vector<size_t> &about) const {
  for (const RuleForm &form : read_.forms) {
    if (!form.when.has_value() || !absl::c_linear_search(about, form.rule)) {
      continue;
    }
    std::string words;
    ASSIGN_OR_RETURN(std::optional<Answer> answer,
                     Unmet(form, *form.when, words));
    if (!answer.has_value()) continue;
    Outcome outcome{.kind = answer->possible == Possible::kUnknown
                                ? Finding::Kind::kUndecided
                                : Finding::Kind::kForbiddenCondition,
                    .words = std::move(words),
                    .rules = {form.rule}};
    outcome.rules.insert(outcome.rules.end(), answer->rules.begin(),
                         answer->rules.end());
    return outcome;
  }
  return std::nullopt;
}

absl::StatusOr<std::optional<RuleLogic::Outcome>> RuleLogic::Answered(
    const Job &job) const {
  if (job.base.has_value()) {
    // A permission: an act that it allows must be possible.
    ASSIGN_OR_RETURN(std::optional<Answer> answer,
                     Forced(*job.base, job.query));
    if (!answer.has_value()) return std::nullopt;
    size_t may = job.query.about.front();
    Outcome outcome{.kind = answer->possible == Possible::kUnknown
                                ? Finding::Kind::kUndecided
                                : Finding::Kind::kUnusable,
                    .words = job.query.words,
                    .rules = answer->rules};
    std::erase(outcome.rules, may);
    outcome.rules.insert(outcome.rules.begin(), may);
    return outcome;
  }
  ASSIGN_OR_RETURN(std::optional<Answer> answer, Decide(job.query));
  if (!answer.has_value() || answer->possible == Possible::kYes) {
    return std::nullopt;
  }
  if (answer->possible == Possible::kUnknown) {
    return Outcome{.kind = Finding::Kind::kUndecided,
                   .words = job.query.words,
                   .rules = job.query.about};
  }
  ASSIGN_OR_RETURN(std::optional<Outcome> forbidden,
                   ForbiddenCondition(job.query.about));
  if (forbidden.has_value()) return forbidden;
  return Outcome{.kind = Finding::Kind::kContradiction,
                 .words = job.query.words,
                 .rules = answer->rules};
}

absl::Status RuleLogic::AskAll(
    size_t count,
    absl::FunctionRef<absl::StatusOr<std::optional<Outcome>>(size_t)> find,
    Findings &findings) const {
  absl::FixedArray<std::optional<Outcome>> found(count);
  absl::FixedArray<absl::Status> errors(count);
  RETURN_IF_ERROR(InParallel(count, threads_, [&](size_t i) {
    absl::StatusOr<std::optional<Outcome>> got = find(i);
    if (got.ok()) {
      found[i] = *std::move(got);
    } else {
      errors[i] = got.status();
    }
  }));
  for (size_t i = 0; i < count; ++i) {
    RETURN_IF_ERROR(errors[i]);
    const std::optional<Outcome> &outcome = found[i];
    if (outcome.has_value()) {
      Report(outcome->kind, outcome->words, outcome->rules, findings);
    }
  }
  return absl::OkStatus();
}

void RuleLogic::CheckDuties(Jobs &jobs) const {
  for (const RuleForm &duty : read_.forms) {
    if (!duty.IsDuty()) continue;
    jobs.emplace_back([this, &duty] { return OfDuty(duty); });
  }
}

RuleLogic::Job RuleLogic::OfDuty(const RuleForm &duty) const {
  SceneBuilder builder(kinds_);
  builder.Condition(duty.when);
  builder.Subjects(duty.subjects);
  return {.query = {.scene = builder.scene(),
                    .words = builder.words(),
                    .about = {duty.rule}}};
}

bool RuleLogic::VerbsRelated(const RuleForm &first,
                             const RuleForm &second) const {
  const WordList &words = kinds_.words();
  return absl::c_any_of(first.verbs, [&](const std::string &one) {
    return absl::c_any_of(second.verbs, [&](const std::string &other) {
      return words.IsVerbKindOf(one, other) || words.IsVerbKindOf(other, one);
    });
  });
}

bool RuleLogic::SubjectsMayMeet(const RuleForm &first,
                                const RuleForm &second) const {
  return absl::c_any_of(first.subjects, [&](const RuleNoun &one) {
    return absl::c_any_of(second.subjects, [&](const RuleNoun &other) {
      return kinds_.MayBeOne(one.term, other.term);
    });
  });
}

// An absent object meets any.
bool RuleLogic::ObjectsMayMeet(
    absl::optional_ref<const RuleNoun> first,
    absl::optional_ref<const RuleNoun> second) const {
  if (!first.has_value() || !second.has_value()) return true;
  return kinds_.MayBeOne(first->term, second->term);
}

// One question for each object of the duty and of the ban that may be one.
void RuleLogic::CheckDutyAgainstBan(const RuleForm &duty, const RuleForm &ban,
                                    Jobs &jobs) const {
  bool only = ban.modal == RuleModal::kOnlyMay;
  if (!VerbsRelated(duty, ban) || (!only && !SubjectsMayMeet(duty, ban))) {
    return;
  }
  bool by_instead = !ban.Forbids() && ban.only.empty();
  std::vector<RuleNoun> banned = by_instead ? ban.instead : Flat(ban.objects);
  for (const std::optional<RuleNoun> &one : OrNone(Flat(duty.objects))) {
    for (const std::optional<RuleNoun> &other : OrNone(banned)) {
      if (!ObjectsMayMeet(one, other)) continue;
      jobs.emplace_back([this, &duty, &ban, one, other] {
        return OfPair(duty, ban, one, other);
      });
    }
  }
}

// The two scenes in one, where `one` is the object of the duty and `other` that
// of the ban.
RuleLogic::Job RuleLogic::OfPair(const RuleForm &duty, const RuleForm &ban,
                          absl::optional_ref<const RuleNoun> one,
                          absl::optional_ref<const RuleNoun> other) const {
  SceneBuilder builder(kinds_);
  builder.Condition(duty.when);
  builder.Subjects(duty.subjects);
  bool shared =
      one.has_value() &&
      (one->every || (other.has_value() && kinds_.NounWithin(*other, *one)));
  int object = shared ? builder.Thing(*one, true) : -1;
  bool only = ban.modal == RuleModal::kOnlyMay;
  builder.NextRule(only ? absl::Span<const RuleNoun>() : ban.subjects);
  builder.Condition(ban.when);
  if (!only) builder.Subjects(ban.subjects);
  if (shared && other.has_value()) builder.scene().Know(object, *other);
  if (only) KeepOut(builder, duty, ban);
  return {.query = {.scene = builder.scene(),
                    .words = builder.words(),
                    .about = {duty.rule, ban.rule}}};
}

// Of `Only S`: whoever has the duty is no S, unless every one of them is.
void RuleLogic::KeepOut(SceneBuilder &builder, const RuleForm &duty,
                        const RuleForm &only) const {
  for (const RuleNoun &subject : duty.subjects) {
    bool allowed = absl::c_any_of(only.subjects, [&](const RuleNoun &may) {
      return kinds_.NounWithin(subject, may);
    });
    if (allowed) continue;
    int agent = builder.Thing(subject, false);
    for (const RuleNoun &may : only.subjects) {
      builder.scene().Fact(NotOf(builder.scene().Is(agent, may)));
    }
  }
}

void RuleLogic::CheckDutiesAgainstBans(Jobs &jobs) const {
  for (const RuleForm &duty : read_.forms) {
    if (!duty.IsDuty()) continue;
    for (const RuleForm &ban : read_.forms) {
      if (&ban == &duty || !ban.IsBan()) continue;
      CheckDutyAgainstBan(duty, ban, jobs);
    }
  }
}

// Whether two duties may clash: one says what not to do instead, or a ban
// speaks of what one of them does.
bool RuleLogic::MayClash(const RuleForm &duty, const RuleForm &other) const {
  if (!SubjectsMayMeet(duty, other)) return false;
  if (!duty.instead.empty() || !other.instead.empty()) return true;
  return absl::c_any_of(read_.forms, [&](const RuleForm &ban) {
    return ban.IsBan() && (VerbsRelated(duty, ban) || VerbsRelated(other, ban));
  });
}

void RuleLogic::CheckDutiesAgainstDuties(Jobs &jobs) const {
  for (size_t i = 0; i < read_.forms.size(); ++i) {
    const RuleForm &duty = read_.forms[i];
    if (!duty.IsDuty() || !duty.when.has_value()) continue;
    for (const RuleForm &other : absl::MakeSpan(read_.forms).subspan(i + 1)) {
      if (!other.IsDuty() || !other.when.has_value() ||
          !MayClash(duty, other)) {
        continue;
      }
      jobs.emplace_back([this, &duty, &other] { return OfDuties(duty, other); });
    }
  }
}

RuleLogic::Job RuleLogic::OfDuties(const RuleForm &duty,
                                   const RuleForm &other) const {
  SceneBuilder builder(kinds_);
  builder.Condition(duty.when);
  builder.Subjects(duty.subjects);
  builder.NextRule(other.subjects);
  builder.Condition(other.when);
  builder.Subjects(other.subjects);
  return {.query = {.scene = builder.scene(),
                    .words = builder.words(),
                    .about = {duty.rule, other.rule}}};
}

void RuleLogic::CheckRings(Jobs &jobs) const {
  for (std::vector<size_t> &duties : RingsOf(read_.forms, kinds_)) {
    jobs.emplace_back([this, ring = std::move(duties)] { return OfRing(ring); });
  }
}

// The act that the first duty is to be kept before, where there is one of
// everybody that has a duty of the ring, and of what each is a duty towards.
RuleLogic::Job RuleLogic::OfRing(absl::Span<const size_t> ring) const {
  SceneBuilder builder(kinds_);
  builder.Condition(read_.forms[ring.front()].when);
  std::vector<size_t> about;
  for (size_t index : ring) {
    const RuleForm &duty = read_.forms[index];
    about.push_back(duty.rule);
    for (const RuleNoun &subject : duty.subjects) builder.OneOf(subject);
    for (const RuleNoun &object : Flat(duty.objects)) {
      if (object.every) builder.OneOf(object);
    }
  }
  return {.query = {.scene = builder.scene(),
                    .words = builder.words(),
                    .about = std::move(about),
                    .about_only = true}};
}

// An act that the permission allows must be possible.
void RuleLogic::CheckPermissions(Jobs &jobs) const {
  for (const RuleForm &may : read_.forms) {
    if (may.modal != RuleModal::kMay) continue;
    for (const RuleNoun &subject : may.subjects) {
      for (const std::string &verb : may.verbs) {
        // What a thing may be is no act.
        if (verb != "be") CheckEachObject(may, subject, verb, jobs);
      }
    }
  }
}

void RuleLogic::CheckEachObject(const RuleForm &may, const RuleNoun &subject,
                                std::string_view verb,
                                Jobs &jobs) const {
  for (const std::optional<RuleNoun> &noun : OrNone(Flat(may.objects))) {
    jobs.emplace_back([this, &may, &subject, verb, noun] {
      return OfAllowed(may, subject, verb, noun);
    });
  }
}

RuleLogic::Job RuleLogic::OfAllowed(const RuleForm &may, const RuleNoun &subject,
                             std::string_view verb,
                             absl::optional_ref<const RuleNoun> noun) const {
  SceneBuilder builder(kinds_);
  builder.Condition(may.when);
  builder.Subjects({subject});
  int agent = builder.Thing(subject, false);
  int object = noun.has_value() ? builder.Thing(*noun, true) : -1;
  Query base{
      .scene = builder.scene(), .words = builder.words(), .about = {may.rule}};
  builder.Given(verb, agent, object,
                {.phrases = may.readings.front(), .states = may.states});
  return {.query = {.scene = builder.scene(),
                    .words = builder.words(),
                    .about = {may.rule}},
          .base = std::move(base)};
}

absl::StatusOr<std::optional<RuleLogic::Answer>> RuleLogic::Forced(
    const Query &base, const Query &probed) const {
  ASSIGN_OR_RETURN(std::optional<Answer> answer, Decide(probed));
  if (!answer.has_value() || answer->possible == Possible::kYes) {
    return std::nullopt;
  }
  if (answer->possible == Possible::kUnknown) return answer;
  // A scene that is impossible without the act is a contradiction or a
  // forbidden condition, which other questions find.
  ASSIGN_OR_RETURN(std::optional<Answer> before, Decide(base));
  // Were it impossible without the rules, so would `probed` be, which says more.
  Possible without = before.value_or(Answer{}).possible;
  if (without == Possible::kNo) return std::nullopt;
  return without == Possible::kUnknown ? before : answer;
}

absl::StatusOr<std::vector<Finding>> RuleLogic::Contradictions() {
  Jobs jobs;
  CheckDuties(jobs);
  CheckDutiesAgainstBans(jobs);
  CheckDutiesAgainstDuties(jobs);
  CheckRings(jobs);
  CheckPermissions(jobs);
  Findings findings;
  RETURN_IF_ERROR(AskAll(
      jobs.size(), [&](size_t i) { return Answered(jobs[i]()); }, findings));
  RETURN_IF_ERROR(AskAll(
      read_.forms.size(),
      [&](size_t i) { return ForbiddenCondition({read_.forms[i].rule}); },
      findings));
  return std::move(findings.found);
}

// For each way a ban can be broken: a scene without the act, and with it.
void RuleLogic::BanProbes(const RuleForm &form,
                          std::vector<std::pair<Query, Query>> &probes) const {
  bool only = form.modal == RuleModal::kOnlyMay;
  // Of `Only S`, the agent is one of whom nothing else is known.
  std::vector<RuleNoun> subjects;
  if (!only) subjects = form.subjects;
  for (const std::optional<RuleNoun> &subject : OrNone(subjects)) {
    for (const std::string &verb : form.verbs) {
      for (const std::optional<RuleNoun> &noun : OrNone(Flat(form.objects))) {
        for (const std::vector<RulePhrase> &reading : form.readings) {
          BanProbe(form, subject, verb, noun,
                   {.phrases = reading, .states = form.states}, probes);
        }
      }
    }
  }
}

void RuleLogic::BanProbe(const RuleForm &form,
                         absl::optional_ref<const RuleNoun> subject,
                         std::string_view verb,
                         absl::optional_ref<const RuleNoun> noun,
                         const Pattern &pattern,
                         std::vector<std::pair<Query, Query>> &probes) const {
  SceneBuilder builder(kinds_);
  builder.Condition(form.when);
  if (subject.has_value()) builder.Subjects({*subject});
  int agent =
      subject.has_value() ? builder.Thing(*subject, false) : builder.Unnamed();
  int object = noun.has_value() ? builder.Thing(*noun, true) : -1;
  Query base{.scene = builder.scene(),
             .words = builder.words(),
             .about = {form.rule},
             .excluded = form.rule};
  if (verb == "be") {
    if (noun.has_value()) builder.scene().Know(agent, *noun);
    builder.Facts(Scene::Thing(agent), pattern);
  } else {
    builder.Given(verb, agent, object, pattern);
  }
  if (form.modal == RuleModal::kOnlyMay) {
    for (const RuleNoun &may : form.subjects) {
      builder.scene().Fact(NotOf(builder.scene().Is(agent, may)));
    }
  }
  Query probed{.scene = builder.scene(),
               .words = builder.words(),
               .about = {form.rule},
               .excluded = form.rule};
  probes.emplace_back(std::move(base), std::move(probed));
}

// For each `only P`: the act done without P.
void RuleLogic::OnlyProbes(const RuleForm &form,
                           std::vector<std::pair<Query, Query>> &probes) const {
  for (const RulePhrase &only : form.only) {
    for (const RuleNoun &subject : form.subjects) {
      SceneBuilder builder(kinds_);
      builder.Condition(form.when);
      builder.Subjects({subject});
      int agent = builder.Thing(subject, false);
      std::vector<RuleNoun> objects = Flat(form.objects);
      int object = objects.empty() ? -1 : builder.Thing(objects.front(), true);
      Query base{.scene = builder.scene(),
                 .words = builder.words(),
                 .about = {form.rule},
                 .excluded = form.rule};
      Pattern pattern{.states = form.states};
      for (const RulePhrase &phrase : form.readings.front()) {
        if (phrase.text != only.text) pattern.phrases.push_back(phrase);
      }
      int act = static_cast<int>(builder.scene().acts().size());
      builder.Given(form.verbs.front(), agent, object, pattern);
      builder.scene().Fact(NotOf(builder.scene().Has(Scene::Act(act), only)));
      Query probed{.scene = builder.scene(),
                   .words = builder.words(),
                   .about = {form.rule},
                   .excluded = form.rule};
      probes.emplace_back(std::move(base), std::move(probed));
    }
  }
}

// For each `instead of Y`: the act done to a Y that is none of the objects.
void RuleLogic::InsteadProbes(
    const RuleForm &form, std::vector<std::pair<Query, Query>> &probes) const {
  for (const RuleNoun &other : form.instead) {
    for (const RuleNoun &subject : form.subjects) {
      SceneBuilder builder(kinds_);
      builder.Condition(form.when);
      builder.Subjects({subject});
      int agent = builder.Thing(subject, false);
      int object = builder.Unnamed();
      builder.scene().Know(object, other);
      for (const RuleNoun &wanted : Flat(form.objects)) {
        if (builder.SlotIn(form.when, wanted).thing >= 0) continue;
        builder.scene().Fact(NotOf(builder.scene().Is(object, wanted)));
      }
      Query base{.scene = builder.scene(),
                 .words = builder.words(),
                 .about = {form.rule},
                 .excluded = form.rule};
      builder.Given(form.verbs.front(), agent, object,
                    {.phrases = form.readings.front(), .states = form.states});
      Query probed{.scene = builder.scene(),
                   .words = builder.words(),
                   .about = {form.rule},
                   .excluded = form.rule};
      probes.emplace_back(std::move(base), std::move(probed));
    }
  }
}

// For each object of a duty: the scene, and that nobody does it.
void RuleLogic::DutyProbes(const RuleForm &form,
                           std::vector<std::pair<Query, Query>> &probes) const {
  std::vector<std::vector<RuleNoun>> groups = form.objects;
  if (groups.empty()) groups.emplace_back();
  for (const RuleNoun &subject : form.subjects) {
    for (const std::vector<RuleNoun> &group : groups) {
      DutyProbe(form, subject, group, probes);
    }
  }
}

void RuleLogic::DutyProbe(const RuleForm &form, const RuleNoun &subject,
                          absl::Span<const RuleNoun> group,
                          std::vector<std::pair<Query, Query>> &probes) const {
  SceneBuilder builder(kinds_);
  builder.Condition(form.when);
  builder.Subjects({subject});
  int agent = builder.Thing(subject, false);
  std::vector<Slot> objects;
  for (const RuleNoun &noun : group) {
    Slot slot = builder.SlotIn(form.when, noun);
    // A duty towards each thing needs one to be towards.
    if (group.size() == 1 && noun.every && slot.thing < 0) {
      slot = {.thing = builder.Thing(noun, true)};
    }
    objects.push_back(slot);
  }
  if (objects.empty()) objects.emplace_back();
  Query base{.scene = builder.scene(),
             .words = builder.words(),
             .about = {form.rule},
             .excluded = form.rule};
  Query probed = base;
  for (const std::string &verb : form.verbs) {
    for (const Slot &object : objects) {
      probed.none.push_back({.verb = verb,
                             .agent = {.thing = agent},
                             .object = object,
                             .phrases = form.readings.front(),
                             .states = form.states});
    }
  }
  probes.emplace_back(std::move(base), std::move(probed));
}

std::vector<std::pair<RuleLogic::Query, RuleLogic::Query>> RuleLogic::Probes(
    const RuleForm &form) const {
  std::vector<std::pair<Query, Query>> probes;
  if (form.Forbids()) BanProbes(form, probes);
  if (form.IsDuty()) DutyProbes(form, probes);
  if (!form.Forbids() && form.modal != RuleModal::kMay) {
    OnlyProbes(form, probes);
    if (!form.objects.empty()) InsteadProbes(form, probes);
  }
  return probes;
}

// A rule follows if the others force each thing that it says.
absl::StatusOr<std::optional<RuleLogic::Outcome>> RuleLogic::Redundancy(
    const RuleForm &form) const {
  std::vector<std::pair<Query, Query>> probes = Probes(form);
  if (probes.empty()) return std::nullopt;
  absl::btree_set<size_t> clashed;
  for (const auto &[base, probed] : probes) {
    ASSIGN_OR_RETURN(std::optional<Answer> answer, Forced(base, probed));
    if (!answer.has_value()) return std::nullopt;
    if (answer->possible == Possible::kUnknown) {
      return Outcome{.kind = Finding::Kind::kUndecided,
                     .words = probed.words,
                     .rules = {form.rule}};
    }
    clashed.insert(answer->rules.begin(), answer->rules.end());
  }
  Outcome outcome{.kind = Finding::Kind::kFollows,
                  .words = probes.front().second.words,
                  .rules = {form.rule}};
  outcome.rules.insert(outcome.rules.end(), clashed.begin(), clashed.end());
  return outcome;
}

absl::StatusOr<std::vector<Finding>> RuleLogic::Redundancies() {
  Findings findings;
  RETURN_IF_ERROR(AskAll(
      read_.forms.size(), [&](size_t i) { return Redundancy(read_.forms[i]); },
      findings));
  return std::move(findings.found);
}

// The nouns that a rule with `be`, or a definition, speaks of a thing as.
std::vector<RuleNoun> RuleLogic::StatedNouns() const {
  std::vector<RuleNoun> stated;
  for (const RuleForm &form : read_.forms) {
    if (!absl::c_linear_search(form.verbs, "be")) continue;
    std::vector<RuleNoun> objects = Flat(form.objects);
    stated.insert(stated.end(), objects.begin(), objects.end());
  }
  for (const Definition &definition : read_.definitions) {
    if (!definition.negated) stated.push_back(definition.broad);
  }
  return stated;
}

// The clauses before the last are what holds, and the last is what is judged:
// `claim` says it, and `none` of the scene's acts does it.
absl::StatusOr<RuleLogic::Judged> RuleLogic::Pose(
    const Example &example) const {
  if (example.clauses.empty()) {
    return bedrock::InvalidArgumentErrorBuilder() << "an example of no clause";
  }
  SceneBuilder builder(kinds_);
  for (const RuleClause &clause :
       absl::MakeSpan(example.clauses).first(example.clauses.size() - 1)) {
    for (const RuleClause &one : EachObject(clause)) {
      ASSIGN_OR_RETURN(ClauseForm form, FormOfClause(one, kinds_.words()));
      builder.Condition(form);
    }
  }
  ASSIGN_OR_RETURN(ClauseForm last,
                   FormOfClause(example.clauses.back(), kinds_.words()));
  if (last.clause.verb.empty()) {
    return bedrock::InvalidArgumentErrorBuilder() << "judges no verb";
  }
  std::vector<std::string> claim;
  std::vector<Pattern> none{};
  for (const RuleClause &one : EachObject(last.clause)) {
    claim.push_back(Claim(builder, one, none));
  }
  builder.scene().AssumeNoMore(StatedNouns());
  std::string said = AllOf(claim);
  Query without{.scene = builder.scene(), .words = builder.words()};
  Query with = without;
  with.scene.Fact(said);
  Query unkept = without;
  if (last.clause.verb == "be") {
    unkept.scene.Fact(NotOf(said));
  } else {
    unkept.none = std::move(none);
  }
  return Judged{.without = std::move(without),
                .with = std::move(with),
                .unkept = std::move(unkept),
                .denied = last.denied};
}

// The formula that says `clause`, which has one object at most; `none` gets
// the pattern of the acts that would do it.
std::string RuleLogic::Claim(SceneBuilder &builder, const RuleClause &clause,
                             std::vector<Pattern> &none) {
  int subject = builder.Thing(clause.subjects.front(), /*object=*/false);
  Pattern pattern = PatternOf(clause);
  Scene &scene = builder.scene();
  if (clause.verb == "be") {
    return IsSo(scene, subject, pattern);
  }
  // Of a thing that an earlier clause names, the act is done to that one; else
  // any of the noun does.
  bool named =
      !clause.objects.empty() && builder.Names(clause.objects.front().term);
  int object =
      clause.objects.empty() ? -1 : builder.Thing(clause.objects.front(), true);
  int act = scene.AddAct(clause.verb, subject, object, /*given=*/false);
  builder.Facts(Scene::Act(act), pattern);
  pattern.agent = {.thing = subject};
  if (named) pattern.object = {.thing = object};
  none.push_back(std::move(pattern));
  return scene.acts()[static_cast<size_t>(act)].present;
}

absl::StatusOr<std::optional<std::vector<size_t>>> RuleLogic::Refusing(
    const Query &query) const {
  ASSIGN_OR_RETURN(std::optional<Answer> answer, Decide(query));
  if (!answer.has_value()) {
    return bedrock::InvalidArgumentErrorBuilder()
           << "the last clause, or that it is not so, cannot be";
  }
  if (answer->possible == Possible::kUnknown) return Undecided();
  if (answer->possible == Possible::kYes) return std::nullopt;
  return answer->rules;
}

absl::StatusOr<std::vector<absl::StatusOr<ExampleResult>>> RuleLogic::JudgeAll(
    absl::Span<const Example> examples) const {
  absl::FixedArray<absl::StatusOr<ExampleResult>> results(examples.size());
  RETURN_IF_ERROR(InParallel(examples.size(), threads_, [&](size_t i) {
    results[i] = Judge(examples[i]);
  }));
  return std::vector<absl::StatusOr<ExampleResult>>(results.begin(),
                                                    results.end());
}

absl::StatusOr<ExampleResult> RuleLogic::Judge(const Example &example) const {
  ASSIGN_OR_RETURN(Judged judged, Pose(example));
  ASSIGN_OR_RETURN(std::optional<Answer> before, Decide(judged.without));
  if (!before.has_value()) {
    return bedrock::InvalidArgumentErrorBuilder()
           << "the clauses before the last say what cannot be";
  }
  if (before->possible == Possible::kUnknown) return Undecided();
  if (before->possible == Possible::kNo) {
    return ExampleResult{.verdict = Verdict::kContradictory,
                         .rules = CiteAll(before->rules)};
  }
  // Of `does not`, what forbids the act requires the clause, and the other
  // way round.
  std::optional<std::vector<size_t>> rules;
  Verdict verdict = Verdict::kForbidden;
  if (judged.denied) {
    ASSIGN_OR_RETURN(rules, Refusing(judged.unkept));
  } else {
    ASSIGN_OR_RETURN(rules, Refusing(judged.with));
  }
  if (!rules.has_value()) {
    verdict = Verdict::kRequired;
    if (judged.denied) {
      ASSIGN_OR_RETURN(rules, Refusing(judged.with));
    } else {
      ASSIGN_OR_RETURN(rules, Refusing(judged.unkept));
    }
  }
  if (!rules.has_value()) verdict = Verdict::kAllowed;
  ExampleResult result{.verdict = verdict};
  bool named = example.rule.empty() || verdict == Verdict::kAllowed;
  if (rules.has_value()) {
    result.rules = CiteAll(*rules);
    named = named || absl::c_any_of(*rules, [&](size_t rule) {
              return rules_[rule].id == example.rule;
            });
  }
  result.as_expected = verdict == example.verdict && named;
  return result;
}

}  // namespace groundrules
