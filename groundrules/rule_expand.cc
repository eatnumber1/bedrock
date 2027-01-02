// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "groundrules/rule_expand.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/container/btree_set.h"
#include "absl/functional/function_ref.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/types/span.h"
#include "groundrules/rule_form.h"
#include "groundrules/rule_kinds.h"
#include "groundrules/rule_language.h"
#include "groundrules/rule_scene.h"

namespace groundrules {
namespace {

std::vector<RuleNoun> Flat(const std::vector<std::vector<RuleNoun>> &groups) {
  std::vector<RuleNoun> nouns;
  for (const std::vector<RuleNoun> &group : groups) {
    nouns.insert(nouns.end(), group.begin(), group.end());
  }
  return nouns;
}

// The objects of `form`, each by itself; one absent object if it has none.
std::vector<std::optional<RuleNoun>> ObjectsOf(const RuleForm &form) {
  std::vector<RuleNoun> flat = Flat(form.objects);
  std::vector<std::optional<RuleNoun>> objects(flat.begin(), flat.end());
  if (objects.empty()) objects.emplace_back();
  return objects;
}

std::vector<RulePhrase> Without(std::vector<RulePhrase> phrases,
                                const RulePhrase &left_out) {
  std::erase_if(phrases, [&](const RulePhrase &phrase) {
    return phrase.text == left_out.text;
  });
  return phrases;
}

}  // namespace

std::string FitsSlot(Scene &scene, const Slot &slot, int thing) {
  if (slot.thing >= 0) return slot.thing == thing ? "true" : "false";
  if (!slot.noun.has_value()) return "true";
  return thing < 0 ? "false" : scene.Is(thing, *slot.noun);
}

std::string IsSo(Scene &scene, int thing, const Pattern &pattern) {
  std::vector<std::string> all = {FitsSlot(scene, pattern.object, thing)};
  for (const RulePhrase &phrase : pattern.phrases) {
    all.push_back(scene.Has(Scene::Thing(thing), phrase));
  }
  for (const std::string &state : pattern.states) {
    all.push_back(scene.Which(Scene::Thing(thing), state));
  }
  return AllOf(all);
}

std::string Fits(Scene &scene, int act, const Pattern &pattern) {
  SceneAct done = scene.acts()[static_cast<size_t>(act)];
  if (!scene.kinds().words().IsVerbKindOf(done.verb, pattern.verb)) {
    return "false";
  }
  std::vector<std::string> all = {FitsSlot(scene, pattern.agent, done.agent),
                                  FitsSlot(scene, pattern.object, done.object)};
  for (const RulePhrase &phrase : pattern.phrases) {
    all.push_back(scene.Has(Scene::Act(act), phrase));
  }
  for (const std::string &state : pattern.states) {
    all.push_back(scene.Which(Scene::Act(act), state));
  }
  return AllOf(all);
}

std::string NoneFits(Scene &scene, const Pattern &pattern) {
  std::vector<std::string> none;
  if (pattern.verb == "be") {
    for (int thing = 0; thing < scene.things(); ++thing) {
      none.push_back(NotOf(AllOf({FitsSlot(scene, pattern.agent, thing),
                                  IsSo(scene, thing, pattern)})));
    }
  } else {
    for (int act = 0; std::cmp_less(act, scene.acts().size()); ++act) {
      none.push_back(
          NotOf(AllOf({scene.acts()[static_cast<size_t>(act)].present,
                       Fits(scene, act, pattern)})));
    }
  }
  return AllOf(none);
}

Pattern PatternOf(const RuleClause &clause) {
  Pattern pattern{.verb = clause.verb, .states = clause.states};
  pattern.agent.noun = clause.subjects.front();
  if (!clause.objects.empty()) pattern.object.noun = clause.objects.front();
  for (const RulePhrase &phrase : clause.phrases) {
    if (phrase.preposition != "instead of") pattern.phrases.push_back(phrase);
  }
  return pattern;
}

std::vector<Pattern> PatternsOf(
    const RuleForm &form, const Slot &agent,
    absl::FunctionRef<Slot(const RuleNoun &)> slot) {
  std::vector<Pattern> patterns;
  for (const std::string &verb : form.verbs) {
    for (const std::optional<RuleNoun> &object : ObjectsOf(form)) {
      // What a thing is to be is a kind, not a thing of the condition.
      Slot of;
      if (object.has_value()) {
        of = verb == "be" ? Slot{.noun = *object} : slot(*object);
      }
      for (const std::vector<RulePhrase> &reading : form.readings) {
        patterns.push_back({.verb = verb,
                            .agent = agent,
                            .object = of,
                            .phrases = reading,
                            .states = form.states});
      }
    }
  }
  return patterns;
}

namespace {

// What a ban forbids: of `V X instead of Y`, that is to V a Y.
RuleForm Forbidden(const RuleForm &ban) {
  RuleForm forbidden = ban;
  if (ban.Forbids() || !ban.only.empty()) return forbidden;
  forbidden.objects.clear();
  for (const RuleNoun &other : ban.instead) {
    forbidden.objects.push_back({other});
  }
  return forbidden;
}

}  // namespace

RuleSet::RuleSet(const std::vector<RuleForm> &forms,
                 const std::vector<Definition> &definitions, const Kinds &kinds,
                 absl::FunctionRef<bool(size_t, size_t)> linked)
    : forms_(forms),
      definitions_(definitions),
      kinds_(kinds),
      exceptions_(forms.size()),
      carved_(forms.size()) {
  for (size_t ban = 0; ban < forms.size(); ++ban) {
    if (!forms[ban].IsBan()) continue;
    RuleForm forbidden = Forbidden(forms[ban]);
    for (size_t other = 0; other < forms.size(); ++other) {
      if (other != ban && linked(forms[other].rule, forms[ban].rule)) {
        Except(ban, other, forbidden);
      }
    }
  }
}

void RuleSet::Except(size_t ban, size_t other, const RuleForm &forbidden) {
  const RuleForm &exception = forms_[other];
  bool allows = exception.modal == RuleModal::kMay || exception.IsDuty();
  if (allows && Narrower(exception, forbidden) &&
      !Narrower(forbidden, exception)) {
    exceptions_[ban].push_back(other);
  }
  if (exception.IsDuty() && CarvesOut(forms_[ban], exception)) {
    carved_[other].push_back(ban);
  }
}

// A ban of the same act, but of fewer, takes those out of the duty.
bool RuleSet::CarvesOut(const RuleForm &ban, const RuleForm &duty) const {
  if (ban.modal == RuleModal::kOnlyMay || !ban.Forbids() || !ban.only.empty() ||
      !ban.instead.empty()) {
    return false;
  }
  auto banned = [&](const RuleNoun &noun) {
    return absl::c_any_of(Flat(ban.objects), [&](const RuleNoun &other) {
      return noun.term == other.term && noun.qualifier == other.qualifier;
    });
  };
  auto within = [&](const std::vector<RuleNoun> &narrow,
                    const std::vector<RuleNoun> &broad) {
    return absl::c_all_of(narrow, [&](const RuleNoun &noun) {
      return absl::c_any_of(broad, [&](const RuleNoun &other) {
        return kinds_.NounWithin(noun, other);
      });
    });
  };
  return absl::c_all_of(duty.verbs,
                        [&](const std::string &verb) {
                          return absl::c_linear_search(ban.verbs, verb);
                        }) &&
         absl::c_all_of(Flat(duty.objects), banned) &&
         ban.objects.empty() == duty.objects.empty() &&
         within(ban.subjects, duty.subjects) &&
         !within(duty.subjects, ban.subjects) && ReadingsWithin(duty, ban) &&
         absl::c_all_of(ban.states, [&](const std::string &state) {
           return absl::c_linear_search(duty.states, state);
         });
}

// Whether the duty of `form` is not one of `agent`, which a ban takes out.
std::string RuleSet::Carved(Scene &scene, const RuleForm &form,
                            int agent) const {
  std::vector<std::string> any;
  for (size_t index : carved_[static_cast<size_t>(&form - forms_.data())]) {
    const RuleForm &ban = forms_[index];
    for (const Trigger &trigger : TriggersOf(scene, ban)) {
      for (const RuleNoun &noun : ban.subjects) {
        any.push_back(
            AllOf({trigger.guard,
                   FitsSlot(scene, SlotOf(noun, trigger.bound), agent)}));
      }
    }
  }
  return AnyOf(any);
}

bool RuleSet::ConditionWithin(const RuleForm &narrow,
                              const RuleForm &broad) const {
  if (!broad.when.has_value()) return true;
  if (!narrow.when.has_value() || narrow.when->denied != broad.when->denied) {
    return false;
  }
  // A narrower denial denies more.
  return broad.when->denied
             ? kinds_.ClauseWithin(broad.when->clause, narrow.when->clause)
             : kinds_.ClauseWithin(narrow.when->clause, broad.when->clause);
}

bool RuleSet::ReadingsWithin(const RuleForm &narrow,
                             const RuleForm &broad) const {
  return absl::c_all_of(narrow.readings, [&](const auto &reading) {
    return absl::c_any_of(broad.readings, [&](const auto &wide) {
      return absl::c_all_of(wide, [&](const RulePhrase &phrase) {
        // An `only` of the broader rule is what it limits, not what it is of.
        bool limit = absl::c_any_of(broad.only, [&](const RulePhrase &only) {
          return only.text == phrase.text;
        });
        return limit || absl::c_any_of(reading, [&](const RulePhrase &other) {
                 return kinds_.PhraseWithin(other, phrase);
               });
      });
    });
  });
}

bool RuleSet::Narrower(const RuleForm &narrow, const RuleForm &broad) const {
  auto within = [&](const RuleNoun &noun, const std::vector<RuleNoun> &nouns) {
    return absl::c_any_of(nouns, [&](const RuleNoun &other) {
      return kinds_.NounWithin(noun, other);
    });
  };
  bool under = absl::c_all_of(narrow.subjects, [&](const RuleNoun &noun) {
    return within(noun, broad.subjects);
  });
  under = under && absl::c_all_of(narrow.verbs, [&](const std::string &verb) {
            return absl::c_any_of(broad.verbs, [&](const std::string &other) {
              return kinds_.words().IsVerbKindOf(verb, other);
            });
          });
  if (!broad.objects.empty()) {
    std::vector<RuleNoun> objects = Flat(broad.objects);
    under = under && !narrow.objects.empty() &&
            absl::c_all_of(Flat(narrow.objects), [&](const RuleNoun &noun) {
              return within(noun, objects);
            });
  }
  return under && ConditionWithin(narrow, broad) &&
         ReadingsWithin(narrow, broad);
}

size_t RuleSet::RuleOf(std::string_view name) {
  size_t rule = 0;
  size_t end = name.find('_');
  // The name is one that Say() or SayDefinition() made.
  (void)absl::SimpleAtoi(name.substr(1, end - 1), &rule);
  return rule;
}

void RuleSet::Say(Run &run, const RuleForm &form, const std::string &formula) {
  run.scene.Add(absl::StrCat("r", form.rule, "_", run.names++), formula);
}

Slot RuleSet::SlotOf(const RuleNoun &noun, const Bindings &bound) {
  if (noun.qualifier.empty()) {
    for (const auto &[term, thing] : bound) {
      if (term == noun.term) return {.thing = thing};
    }
  }
  return {.noun = noun};
}

std::vector<std::pair<int, std::string>> RuleSet::Subjects(Scene &scene,
                                                           const Slot &slot) {
  if (!slot.noun.has_value()) return {{slot.thing, "true"}};
  std::vector<std::pair<int, std::string>> subjects;
  for (int thing = 0; thing < scene.things(); ++thing) {
    if (scene.CanBe(thing, *slot.noun)) {
      subjects.emplace_back(thing, scene.Is(thing, *slot.noun));
    }
  }
  return subjects;
}

void RuleSet::ThingTriggers(Scene &scene, const ClauseForm &when,
                            std::vector<Trigger> &triggers) {
  const RuleNoun &subject = when.clause.subjects.front();
  Pattern pattern = PatternOf(when.clause);
  for (const auto &[thing, is] : Subjects(scene, {.noun = subject})) {
    std::string so = when.clause.verb.empty() ? std::string("true")
                                              : IsSo(scene, thing, pattern);
    triggers.push_back(
        {.guard = AllOf({is, so}), .bound = {{subject.term, thing}}});
  }
}

void RuleSet::ActTriggers(Scene &scene, const ClauseForm &when,
                          std::vector<Trigger> &triggers) {
  const RuleClause &clause = when.clause;
  std::vector<std::optional<RuleNoun>> objects(clause.objects.begin(),
                                               clause.objects.end());
  if (objects.empty()) objects.emplace_back();
  Pattern pattern = PatternOf(clause);
  for (const std::optional<RuleNoun> &object : objects) {
    pattern.object.noun = object;
    for (int act = 0; std::cmp_less(act, scene.acts().size()); ++act) {
      std::string fits = Fits(scene, act, pattern);
      if (fits == "false") continue;
      const SceneAct &done = scene.acts()[static_cast<size_t>(act)];
      Bindings bound = {{clause.subjects.front().term, done.agent}};
      // An act with no object fits no noun.
      if (pattern.object.noun.has_value()) {
        bound.emplace_back(pattern.object.noun->term, done.object);
      }
      triggers.push_back(
          {.guard = AllOf({done.present, fits}),
           .bound = std::move(bound),
           .act = act});
    }
  }
}

std::vector<RuleSet::Trigger> RuleSet::TriggersOf(Scene &scene,
                                                  const RuleForm &form) {
  std::vector<Trigger> triggers;
  if (!form.when.has_value()) {
    triggers.push_back({.guard = "true"});
  } else if (form.when->denied) {
    triggers.push_back({.guard = scene.Denied(form.when->clause)});
  } else if (form.when->clause.verb.empty() || form.when->clause.verb == "be") {
    ThingTriggers(scene, *form.when, triggers);
  } else {
    ActTriggers(scene, *form.when, triggers);
  }
  return triggers;
}

// A duty of `agent`, where `group` is what `objects` are slots of.
void RuleSet::AddInstance(const RuleForm &form, std::string guard, int agent,
                          const std::vector<Slot> &objects,
                          absl::Span<const RuleNoun> group,
                          std::vector<Instance> &instances) {
  Instance instance{.form = &form, .guard = std::move(guard), .agent = agent};
  for (const std::string &verb : form.verbs) {
    for (size_t i = 0; i < objects.size(); ++i) {
      // What a thing is to be is a kind, not a thing of the condition.
      Slot object = objects[i];
      if (verb == "be" && !group.empty()) object = {.noun = group[i]};
      instance.ways.push_back({.verb = verb, .object = object});
    }
  }
  instances.push_back(std::move(instance));
}

void RuleSet::AddInstances(Scene &scene, const RuleForm &form,
                           const Trigger &trigger, int agent,
                           const std::string &guard,
                           std::vector<Instance> &instances) {
  if (form.objects.empty()) {
    AddInstance(form, guard, agent, {Slot{}}, {}, instances);
  }
  for (const std::vector<RuleNoun> &group : form.objects) {
    Slot first = SlotOf(group.front(), trigger.bound);
    // A duty towards each thing is one for each that the scene has.
    if (group.size() == 1 && group.front().every && first.thing < 0 &&
        !absl::c_linear_search(form.verbs, "be")) {
      for (const auto &[thing, is] : Subjects(scene, first)) {
        AddInstance(form, AllOf({guard, is}), agent, {Slot{.thing = thing}},
                    group, instances);
      }
      continue;
    }
    std::vector<Slot> objects;
    objects.reserve(group.size());
    for (const RuleNoun &noun : group) {
      objects.push_back(SlotOf(noun, trigger.bound));
    }
    AddInstance(form, guard, agent, objects, group, instances);
  }
}

void RuleSet::InstancesOf(Scene &scene, const RuleForm &form,
                          std::vector<Instance> &instances) {
  for (const Trigger &trigger : TriggersOf(scene, form)) {
    size_t others = instances.size();
    for (const RuleNoun &subject : form.subjects) {
      for (const auto &[agent, is] :
           Subjects(scene, SlotOf(subject, trigger.bound))) {
        AddInstances(scene, form, trigger, agent, AllOf({trigger.guard, is}),
                     instances);
      }
    }
    if (!form.before) continue;
    for (Instance &instance : absl::MakeSpan(instances).subspan(others)) {
      instance.before = trigger.act;
    }
  }
}

std::string RuleSet::KeyOf(const Instance &instance, const Way &way) {
  std::string object;
  if (way.object.thing >= 0) {
    object = absl::StrCat("#", way.object.thing);
  } else if (way.object.noun.has_value()) {
    object =
        absl::StrCat(way.object.noun->term, " ", way.object.noun->qualifier);
  }
  return absl::StrCat(instance.form->rule, "|", instance.agent, "|", way.verb,
                      "|", object);
}

// A thing of which only `noun` is known, for a duty to be done to.
int RuleSet::ThingFor(Run &run, const RuleNoun &noun) {
  auto [made, added] = run.made.try_emplace({noun.term, noun.qualifier}, -1);
  if (added || !run.shared) {
    made->second = run.scene.AddThing();
    run.scene.Know(made->second, noun);
  }
  return made->second;
}

void RuleSet::AddKeepers(Run &run, const Instance &instance) {
  Scene &scene = run.scene;
  for (const Way &way : instance.ways) {
    if (way.verb == "be") continue;
    std::string key = KeyOf(instance, way);
    if (run.keepers.contains(key)) continue;
    if (scene.acts().size() >= kMostActs) {
      run.whole = false;
      continue;
    }
    int object = way.object.thing;
    if (object < 0 && way.object.noun.has_value()) {
      object = ThingFor(run, *way.object.noun);
    }
    int act = scene.AddAct(way.verb, instance.agent, object, /*given=*/false);
    run.keepers.emplace(key, act);
    std::string done = scene.acts()[static_cast<size_t>(act)].present;
    auto also = [&](const std::string &atom) {
      scene.Fact(absl::StrCat("(=> ", done, " ", atom, ")"));
    };
    for (const RulePhrase &phrase : instance.form->readings.front()) {
      also(scene.Has(Scene::Act(act), phrase));
    }
    for (const std::string &state : instance.form->states) {
      also(scene.Which(Scene::Act(act), state));
    }
  }
}

void RuleSet::AddActs(Run &run, absl::Span<const RuleForm *const> forms,
                      size_t rounds) {
  for (size_t round = 0; round < rounds; ++round) {
    size_t before = run.scene.acts().size();
    // The instances of a round are of the acts before it.
    std::vector<Instance> instances;
    for (const RuleForm *form : forms) {
      if (form->IsDuty()) InstancesOf(run.scene, *form, instances);
    }
    for (const Instance &instance : instances) AddKeepers(run, instance);
    if (run.scene.acts().size() == before) return;
  }
}

void RuleSet::SayDuty(Run &run, const Instance &instance) const {
  Scene &scene = run.scene;
  std::vector<std::string> kept;
  for (const Way &way : instance.ways) {
    Pattern pattern{.verb = way.verb,
                    .agent = {.thing = instance.agent},
                    .object = way.object,
                    .phrases = instance.form->readings.front(),
                    .states = instance.form->states};
    if (way.verb == "be") {
      kept.push_back(IsSo(scene, instance.agent, pattern));
      continue;
    }
    // Without an act of its own, a duty may look unkept that one more act
    // would keep: it is not said.
    if (!run.keepers.contains(KeyOf(instance, way))) return;
    for (int act = 0; std::cmp_less(act, scene.acts().size()); ++act) {
      std::string done = scene.acts()[static_cast<size_t>(act)].present;
      std::string fits = Fits(scene, act, pattern);
      if (fits == "false") continue;
      // One act of each duty is enough, however often the duty is due: what is
      // done before the first time is done before every other.
      std::string early = instance.before < 0
                              ? std::string("true")
                              : scene.Earlier(act, instance.before);
      kept.push_back(AllOf({done, fits, early}));
    }
  }
  Say(run, *instance.form,
      AnyOf({NotOf(instance.guard),
             Carved(scene, *instance.form, instance.agent), AnyOf(kept)}));
}

// `V X instead of Y`: no V of a Y that is no X.
void RuleSet::SayInstead(Run &run, const Instance &instance) const {
  Scene &scene = run.scene;
  const RuleForm &form = *instance.form;
  for (int act = 0; std::cmp_less(act, scene.acts().size()); ++act) {
    SceneAct done = scene.acts()[static_cast<size_t>(act)];
    bool verb = absl::c_any_of(instance.ways, [&](const Way &way) {
      return kinds_.words().IsVerbKindOf(done.verb, way.verb);
    });
    if (done.agent != instance.agent || done.object < 0 || !verb) continue;
    std::vector<std::string> wanted;
    wanted.reserve(instance.ways.size());
    for (const Way &way : instance.ways) {
      wanted.push_back(FitsSlot(scene, way.object, done.object));
    }
    for (const RuleNoun &other : form.instead) {
      Say(run, form,
          NotOf(
              AllOf({instance.guard, done.present, scene.Is(done.object, other),
                     NotOf(AnyOf(wanted)), NotOf(Exempt(scene, form, act))})));
    }
  }
}

std::string RuleSet::Exempt(Scene &scene, const RuleForm &form, int act) const {
  size_t index = static_cast<size_t>(&form - forms_.data());
  std::vector<std::string> any;
  int agent = scene.acts()[static_cast<size_t>(act)].agent;
  for (size_t other : exceptions_[index]) {
    const RuleForm &exception = forms_[other];
    for (const Trigger &trigger : TriggersOf(scene, exception)) {
      std::vector<std::string> subject;
      subject.reserve(exception.subjects.size());
      for (const RuleNoun &noun : exception.subjects) {
        subject.push_back(FitsSlot(scene, SlotOf(noun, trigger.bound), agent));
      }
      std::string by = AnyOf(subject);
      auto slot = [&](const RuleNoun &noun) {
        return SlotOf(noun, trigger.bound);
      };
      for (const Pattern &pattern : PatternsOf(exception, {}, slot)) {
        any.push_back(AllOf({trigger.guard, by, Fits(scene, act, pattern)}));
      }
    }
  }
  return AnyOf(any);
}

void RuleSet::SayBan(Run &run, const RuleForm &form, const Trigger &trigger,
                     const Pattern &pattern) const {
  Scene &scene = run.scene;
  if (pattern.verb == "be") {
    for (int thing = 0; thing < scene.things(); ++thing) {
      Say(run, form,
          NotOf(AllOf({trigger.guard, FitsSlot(scene, pattern.agent, thing),
                       IsSo(scene, thing, pattern)})));
    }
    return;
  }
  for (int act = 0; std::cmp_less(act, scene.acts().size()); ++act) {
    SceneAct done = scene.acts()[static_cast<size_t>(act)];
    std::string fits = Fits(scene, act, pattern);
    if (fits == "false") continue;
    std::vector<std::string> all = {trigger.guard, done.present, fits};
    if (form.modal == RuleModal::kOnlyMay) {
      std::vector<std::string> may;
      may.reserve(form.subjects.size());
      for (const RuleNoun &noun : form.subjects) {
        may.push_back(FitsSlot(scene, SlotOf(noun, trigger.bound), done.agent));
      }
      all.push_back(NotOf(AnyOf(may)));
    }
    all.push_back(NotOf(Exempt(scene, form, act)));
    Say(run, form, NotOf(AllOf(all)));
  }
}

void RuleSet::SayBans(Run &run, const RuleForm &form) const {
  for (const Trigger &trigger : TriggersOf(run.scene, form)) {
    auto slot = [&](const RuleNoun &noun) {
      return SlotOf(noun, trigger.bound);
    };
    std::vector<Slot> agents;
    if (form.modal == RuleModal::kOnlyMay) {
      agents.emplace_back();
    } else {
      for (const RuleNoun &noun : form.subjects) agents.push_back(slot(noun));
    }
    for (const Slot &agent : agents) {
      for (const Pattern &pattern : PatternsOf(form, agent, slot)) {
        SayBan(run, form, trigger, pattern);
      }
    }
  }
}

// No act that fits the rest of `pattern` lacks `only`.
void RuleSet::SayLimit(Run &run, const RuleForm &form, const Trigger &trigger,
                       const Pattern &pattern, const RulePhrase &only) const {
  Scene &scene = run.scene;
  Pattern rest = pattern;
  rest.phrases = Without(pattern.phrases, only);
  for (int act = 0; std::cmp_less(act, scene.acts().size()); ++act) {
    std::string fits = Fits(scene, act, rest);
    if (fits == "false") continue;
    std::string done = scene.acts()[static_cast<size_t>(act)].present;
    Say(run, form,
        NotOf(AllOf({trigger.guard, done, fits,
                     NotOf(scene.Has(Scene::Act(act), only)),
                     NotOf(Exempt(scene, form, act))})));
  }
}

// `only P`: whoever the rule speaks of does it in no other way.
void RuleSet::SayOnly(Run &run, const RuleForm &form) const {
  for (const Trigger &trigger : TriggersOf(run.scene, form)) {
    auto slot = [&](const RuleNoun &noun) {
      return SlotOf(noun, trigger.bound);
    };
    for (const RuleNoun &subject : form.subjects) {
      for (const Pattern &pattern : PatternsOf(form, slot(subject), slot)) {
        for (const RulePhrase &only : form.only) {
          SayLimit(run, form, trigger, pattern, only);
        }
      }
    }
  }
}

void RuleSet::SayDenied(Run &run) {
  Scene &scene = run.scene;
  for (const auto &[atom, clause] : scene.denied()) {
    scene.Fact(AnyOf({NotOf(atom), NoneFits(scene, PatternOf(clause))}));
  }
}

bool RuleSet::SayDefinition(Run &run, const Definition &definition, int thing,
                            absl::btree_set<std::pair<size_t, int>> &said) {
  Scene &scene = run.scene;
  bool mentioned =
      scene.Mentions(thing, definition.narrow) &&
      (!definition.negated || scene.Mentions(thing, definition.broad));
  if (!mentioned || !said.emplace(definition.rule, thing).second) {
    return false;
  }
  std::string narrow = scene.Is(thing, definition.narrow);
  std::string broad = scene.Is(thing, definition.broad);
  std::string formula = definition.negated ? NotOf(AllOf({narrow, broad}))
                                           : AnyOf({NotOf(narrow), broad});
  scene.Add(absl::StrCat("r", definition.rule, "_", run.names++), formula);
  return true;
}

void RuleSet::SayDefinitions(Run &run) const {
  absl::btree_set<std::pair<size_t, int>> said;
  bool more = true;
  while (more) {
    more = false;
    for (const Definition &definition : definitions_) {
      for (int thing = 0; thing < run.scene.things(); ++thing) {
        more = SayDefinition(run, definition, thing, said) || more;
      }
    }
    more = run.scene.Close() || more;
  }
}

void RuleSet::SayForm(Run &run, const RuleForm &form) const {
  std::vector<Instance> instances;
  bool instead =
      !run.bans_only && !form.instead.empty() && !form.objects.empty() &&
      (form.modal == RuleModal::kMust || form.modal == RuleModal::kShould);
  if ((!run.bans_only && form.IsDuty()) || instead) {
    InstancesOf(run.scene, form, instances);
  }
  for (const Instance &instance : instances) {
    if (form.IsDuty()) SayDuty(run, instance);
    if (instead) SayInstead(run, instance);
  }
  if (form.Forbids()) SayBans(run, form);
  // A `must not` with `only` is a ban with the phrase.
  if (!form.only.empty() &&
      (!form.Forbids() || form.modal == RuleModal::kOnlyMay)) {
    SayOnly(run, form);
  }
}

bool RuleSet::Expand(Scene &scene, const Choice &choice,
                     absl::FunctionRef<void(Scene &)> more) const {
  Run run{.scene = scene, .bans_only = choice.bans_only, .shared = choice.first_only};
  std::vector<const RuleForm *> forms;
  std::vector<const RuleForm *> others;
  for (const RuleForm &form : forms_) {
    if (form.rule == choice.excluded) continue;
    bool first = absl::c_linear_search(choice.first, form.rule);
    if (!first && choice.first_only) continue;
    (first ? forms : others).push_back(&form);
  }
  forms.insert(forms.end(), others.begin(), others.end());
  if (!choice.bans_only) {
    AddActs(run, forms, choice.first_only ? kMostActs : kRounds);
  }
  for (const RuleForm *form : forms) SayForm(run, *form);
  SayDenied(run);
  more(scene);
  SayDefinitions(run);
  return run.whole;
}

}  // namespace groundrules
