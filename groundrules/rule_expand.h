// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The rules said of a scene (rule_scene.h): what each duty has somebody do,
// what no ban lets anybody do, and what the definitions call each thing.
#ifndef GROUNDRULES_RULE_EXPAND_H_
#define GROUNDRULES_RULE_EXPAND_H_

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/base/attributes.h"
#include "absl/base/nullability.h"
#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/functional/function_ref.h"
#include "absl/types/span.h"
#include "groundrules/rule_form.h"
#include "groundrules/rule_kinds.h"
#include "groundrules/rule_language.h"
#include "groundrules/rule_scene.h"

namespace groundrules {

// How often an act that keeps a duty may set off another duty. chosen: as long
// as the chains of duties that a reader follows. A ring of duties is followed
// to its end (RuleSet::Choice).
inline constexpr size_t kRounds = 3;
// The acts that one scene may have.
// chosen: well over what any scene of bedrock's rules has, and few enough for Z3.
inline constexpr size_t kMostActs = 400;

// Who or what a rule speaks of: one thing of the scene, any of a noun, or else
// anything.
struct Slot {
  int thing = -1;
  std::optional<RuleNoun> noun{};
};

// What an act must be to fit.
struct Pattern {
  std::string verb{};
  Slot agent{};
  Slot object{};
  std::vector<RulePhrase> phrases{};
  std::vector<std::string> states{};
};

// Whether `act` fits, done or not.
std::string Fits(Scene &scene, int act, const Pattern &pattern);
// Whether the object, phrases and states of `pattern` are so of `thing`, for a
// clause with `be`.
std::string IsSo(Scene &scene, int thing, const Pattern &pattern);
// Whether the agent of `pattern` may be `thing`.
std::string FitsSlot(Scene &scene, const Slot &slot, int thing);
// No act that is done fits `pattern`; with `be`, its agent is not so.
std::string NoneFits(Scene &scene, const Pattern &pattern);

// The pattern of a clause, whose nouns are read as any of them.
Pattern PatternOf(const RuleClause &clause);

class RuleSet {
 public:
  // All three outlive this. `linked` says whether one of two rules may be an
  // exception to the other, by their files.
  RuleSet(const std::vector<RuleForm> &forms ABSL_ATTRIBUTE_LIFETIME_BOUND,
          const std::vector<Definition> &definitions
              ABSL_ATTRIBUTE_LIFETIME_BOUND,
          const Kinds &kinds ABSL_ATTRIBUTE_LIFETIME_BOUND,
          absl::FunctionRef<bool(size_t, size_t)> linked);

  // Which rules Expand() says of a scene.
  struct Choice {
    std::optional<size_t> excluded{};
    absl::Span<const size_t> first{};  // said before the others
    bool bans_only = false;
    // Only `first` and the definitions, and its duties are followed until they
    // set off no new act: a ring of them closes. What they are done to is one
    // thing for each noun, or a ring would make ever more of who has them.
    bool first_only = false;
  };
  // Says the rules of `choice` of `scene`, with the acts that their duties have
  // done. `more` may say more of the scene once its acts are all there. An
  // assertion of rule n is named rn_k.
  // False if the scene would have more than kMostActs: then duties were left
  // out, and that it is possible says nothing.
  bool Expand(Scene &scene, const Choice &choice,
              absl::FunctionRef<void(Scene &)> more) const;

  // The rule of the assertion `name`.
  static size_t RuleOf(std::string_view name);

 private:
  // Whom a condition speaks of, by the term.
  using Bindings = std::vector<std::pair<std::string, int>>;
  // A case in which the condition of a rule holds.
  struct Trigger {
    std::string guard;
    Bindings bound{};
    int act = -1;  // the act that the condition says is done, if it is one
  };
  struct Way {
    std::string verb{};
    Slot object{};
  };
  // A duty of one thing in one case: it is kept by one of the ways.
  struct Instance {
    const RuleForm *absl_nonnull form;
    std::string guard;
    int agent;
    std::vector<Way> ways{};
    int before = -1;  // the act that it is to be kept before, if there is one
  };
  // What one call of Expand() keeps.
  struct Run {
    Scene &scene;
    bool bans_only = false;
    // Whether the duties of one noun are done to one thing, not each to its own.
    bool shared = false;
    bool whole = true;  // no act was left out
    // The thing that was made for each noun.
    absl::btree_map<std::pair<std::string, std::string>, int> made{};
    // The act that was added for a duty, by what it is for.
    absl::btree_map<std::string, int> keepers{};
    size_t names = 0;
  };

  static void Say(Run &run, const RuleForm &form, const std::string &formula);
  static Slot SlotOf(const RuleNoun &noun, const Bindings &bound);
  static std::vector<Trigger> TriggersOf(Scene &scene, const RuleForm &form);
  static void ThingTriggers(Scene &scene, const ClauseForm &when,
                            std::vector<Trigger> &triggers);
  static void ActTriggers(Scene &scene, const ClauseForm &when,
                          std::vector<Trigger> &triggers);
  // The things that may be the subject, each with when it is.
  static std::vector<std::pair<int, std::string>> Subjects(Scene &scene,
                                                           const Slot &slot);
  static void InstancesOf(Scene &scene, const RuleForm &form,
                          std::vector<Instance> &instances);
  static void AddInstance(const RuleForm &form, std::string guard, int agent,
                          const std::vector<Slot> &objects,
                          absl::Span<const RuleNoun> group,
                          std::vector<Instance> &instances);
  static void AddInstances(Scene &scene, const RuleForm &form,
                           const Trigger &trigger, int agent,
                           const std::string &guard,
                           std::vector<Instance> &instances);
  static std::string KeyOf(const Instance &instance, const Way &way);
  static int ThingFor(Run &run, const RuleNoun &noun);
  static void AddKeepers(Run &run, const Instance &instance);
  static void AddActs(Run &run, absl::Span<const RuleForm *const> forms,
                      size_t rounds);
  void SayDuty(Run &run, const Instance &instance) const;
  // Whether forms_[other] is an exception to the ban forms_[ban], which forbids
  // `forbidden`, or the ban one to its duty.
  void Except(size_t ban, size_t other, const RuleForm &forbidden);
  // Whether the ban `ban` takes some of those who have `duty` out of it.
  bool CarvesOut(const RuleForm &ban, const RuleForm &duty) const;
  std::string Carved(Scene &scene, const RuleForm &form, int agent) const;
  void SayInstead(Run &run, const Instance &instance) const;
  void SayBans(Run &run, const RuleForm &form) const;
  void SayBan(Run &run, const RuleForm &form, const Trigger &trigger,
              const Pattern &pattern) const;
  void SayLimit(Run &run, const RuleForm &form, const Trigger &trigger,
                const Pattern &pattern, const RulePhrase &only) const;
  void SayOnly(Run &run, const RuleForm &form) const;
  static void SayDenied(Run &run);
  void SayForm(Run &run, const RuleForm &form) const;
  void SayDefinitions(Run &run) const;
  static bool SayDefinition(Run &run, const Definition &definition, int thing,
                            absl::btree_set<std::pair<size_t, int>> &said);
  // Whether `act` fits an exception to the rule of `form`.
  std::string Exempt(Scene &scene, const RuleForm &form, int act) const;
  bool Narrower(const RuleForm &narrow, const RuleForm &broad) const;
  bool ConditionWithin(const RuleForm &narrow, const RuleForm &broad) const;
  bool ReadingsWithin(const RuleForm &narrow, const RuleForm &broad) const;

  const std::vector<RuleForm> &forms_;
  const std::vector<Definition> &definitions_;
  const Kinds &kinds_;
  // For each form, the forms that are exceptions to it.
  std::vector<std::vector<size_t>> exceptions_;
  // For each duty, the bans that take some out of it.
  std::vector<std::vector<size_t>> carved_;
};

// The patterns of each verb, object and reading of `form`, with the agent and
// object that `slot` gives of a noun.
std::vector<Pattern> PatternsOf(const RuleForm &form, const Slot &agent,
                                absl::FunctionRef<Slot(const RuleNoun &)> slot);

}  // namespace groundrules

#endif  // GROUNDRULES_RULE_EXPAND_H_
