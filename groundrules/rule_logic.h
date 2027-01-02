// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The rules as logic: Z3 finds contradictions between several rules, rules
// that follow from others, and what the rules say of an example. A question is
// about a scene of a few things and acts, such as `push(agent, main)`.
// Two terms share no thing unless one is a kind of the other, a third is a
// kind of both, both end in one term or one is a name in backticks: what the
// word list leaves out can hide or make up a contradiction, and no finding is
// a proof about the rules as people mean them. An act is not before and after
// one thing, and what a duty wants before an act is earlier than it. Only a
// ring of duties that wait for each other is followed for more than kRounds.
// NotRead() has what no question reads. `only` says how, not that, it is done.
#ifndef GROUNDRULES_RULE_LOGIC_H_
#define GROUNDRULES_RULE_LOGIC_H_

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/base/attributes.h"
#include "absl/container/btree_set.h"
#include "absl/functional/any_invocable.h"
#include "absl/functional/function_ref.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/types/optional_ref.h"
#include "absl/types/span.h"
#include "groundrules/rule_examples.h"
#include "groundrules/rule_expand.h"
#include "groundrules/rule_form.h"
#include "groundrules/rule_kinds.h"
#include "groundrules/rule_language.h"
#include "groundrules/rule_solver.h"

namespace groundrules {

// One sentence of a rule file.
struct LogicRule {
  std::string id;  // the file below docs/rules, `process/worktrees`
  std::vector<std::string> exception_to;  // such ids
  RuleSentence sentence;
};

struct Finding {
  enum class Kind {
    kContradiction,  // nobody can keep `rules` where `scene` holds
    kUnusable,       // the first of `rules` allows what the others always ban
    kFollows,        // the first of `rules`, no permission, follows from them
    kUndecided,      // Z3 gave no answer, or the scene has too many acts
    // The condition of the first of `rules` holds only where the others are
    // broken.
    kForbiddenCondition,
  };
  Kind kind{};
  std::string scene;               // in words
  std::vector<std::string> rules;  // `process/worktrees: An agent must ...`
};

struct ExampleResult {
  Verdict verdict = Verdict::kAllowed;  // what they do say
  std::vector<std::string> rules{};     // those that say so, as in Finding
  bool as_expected = false;
};

class RuleLogic {
 public:
  // All three outlive this. The questions are asked on `threads` threads, so
  // `solver` must be safe to call from as many; what is found, and its order,
  // is the same for any number.
  RuleLogic(absl::Span<const LogicRule> rules ABSL_ATTRIBUTE_LIFETIME_BOUND,
            const WordList &words ABSL_ATTRIBUTE_LIFETIME_BOUND,
            RuleSolver &solver ABSL_ATTRIBUTE_LIFETIME_BOUND, int threads);
  // set_ holds references to the members before it.
  RuleLogic(const RuleLogic &) = delete;
  RuleLogic &operator=(const RuleLogic &) = delete;
  RuleLogic(RuleLogic &&) = delete;
  RuleLogic &operator=(RuleLogic &&) = delete;
  ~RuleLogic() = default;

  // Contradictions and permissions that cannot be used, each set of rules once.
  // A contradiction that needs no condition hides what else there is to find of
  // the same things, here and in Redundancies(): correct it and ask again.
  absl::StatusOr<std::vector<Finding>> Contradictions();
  // Rules that follow from the others.
  absl::StatusOr<std::vector<Finding>> Redundancies();
  absl::StatusOr<ExampleResult> Judge(const Example &example) const;
  // Judge() of each, in order. An error is of a thread that could not start.
  absl::StatusOr<std::vector<absl::StatusOr<ExampleResult>>> JudgeAll(
      absl::Span<const Example> examples) const;

  // The sentences that no question reads, with the reason.
  std::vector<std::string> NotRead() const { return read_.not_read; }

 private:
  // The sentences, as the questions read them.
  struct Sentences {
    std::vector<RuleForm> forms;
    std::vector<Definition> definitions;
    std::vector<std::string> not_read;
  };
  // A scene and what is asked of it.
  struct Query;
  // The questions of an example.
  struct Judged;
  class SceneBuilder;
  // One question of Contradictions(), and what one of them found.
  struct Job;
  // There are thousands, and a scene is large: each is made when it is asked.
  using Jobs = std::vector<absl::AnyInvocable<Job() const>>;
  struct Outcome;
  // Why a scene is impossible, or that it is not.
  struct Answer {
    Possible possible = Possible::kYes;
    std::vector<size_t> rules{};  // if kNo
  };
  // The findings so far, and the rules of each.
  struct Findings {
    std::vector<Finding> found;
    absl::btree_set<std::pair<Finding::Kind, std::vector<size_t>>> seen;
  };

  static Sentences Read(absl::Span<const LogicRule> rules,
                        const WordList &words);
  std::string Cite(size_t rule) const;
  std::vector<std::string> CiteAll(absl::Span<const size_t> rules) const;
  void Report(Finding::Kind kind, const std::string &scene,
              const std::vector<size_t> &rules, Findings &findings) const;
  // The question of `query`. `whole` is whether the scene had room for every
  // act.
  Question Asked(const Query &query, bool &whole) const;
  // nullopt if the scene is impossible without the rules.
  absl::StatusOr<std::optional<Answer>> Decide(const Query &query) const;

  // Asks what `job` asks: nullopt if it finds nothing.
  absl::StatusOr<std::optional<Outcome>> Answered(const Job &job) const;
  // Why the condition `when` of `form` cannot hold, or nullopt. `words` gets
  // the scene.
  absl::StatusOr<std::optional<Answer>> Unmet(const RuleForm &form,
                                              const ClauseForm &when,
                                              std::string &words) const;
  // The finding if the condition of one of `about` is impossible by the other
  // rules.
  absl::StatusOr<std::optional<Outcome>> ForbiddenCondition(
      const std::vector<size_t> &about) const;
  // What `find` gives for each number below `count`, reported in order.
  absl::Status AskAll(
      size_t count,
      absl::FunctionRef<absl::StatusOr<std::optional<Outcome>>(size_t)> find,
      Findings &findings) const;
  void CheckDuties(Jobs &jobs) const;
  void CheckDutiesAgainstBans(Jobs &jobs) const;
  void CheckDutyAgainstBan(const RuleForm &duty, const RuleForm &ban,
                           Jobs &jobs) const;
  Job OfDuty(const RuleForm &duty) const;
  Job OfPair(const RuleForm &duty, const RuleForm &ban,
             absl::optional_ref<const RuleNoun> one,
             absl::optional_ref<const RuleNoun> other) const;
  Job OfDuties(const RuleForm &duty, const RuleForm &other) const;
  Job OfAllowed(const RuleForm &may, const RuleNoun &subject,
                std::string_view verb,
                absl::optional_ref<const RuleNoun> noun) const;
  void KeepOut(SceneBuilder &builder, const RuleForm &duty,
               const RuleForm &only) const;
  void CheckDutiesAgainstDuties(Jobs &jobs) const;
  bool MayClash(const RuleForm &duty, const RuleForm &other) const;
  void CheckRings(Jobs &jobs) const;
  Job OfRing(absl::Span<const size_t> ring) const;
  void CheckPermissions(Jobs &jobs) const;
  void CheckEachObject(const RuleForm &may, const RuleNoun &subject,
                       std::string_view verb, Jobs &jobs) const;
  // Whether `probed`, which is `base` with an act more or an act less, is
  // impossible by the rules alone: the rules of the clash, or nullopt.
  absl::StatusOr<std::optional<Answer>> Forced(const Query &base,
                                               const Query &probed) const;
  absl::StatusOr<std::optional<Outcome>> Redundancy(const RuleForm &form) const;
  std::vector<RuleNoun> StatedNouns() const;
  absl::StatusOr<Judged> Pose(const Example &example) const;
  static std::string Claim(SceneBuilder &builder, const RuleClause &clause,
                           std::vector<Pattern> &none);
  // The rules by which `query` is impossible, nullopt if they are not why:
  // of a scene and an act they forbid the act, of a scene and no act that does
  // it they require one.
  absl::StatusOr<std::optional<std::vector<size_t>>> Refusing(
      const Query &query) const;
  std::vector<std::pair<Query, Query>> Probes(const RuleForm &form) const;
  void BanProbes(const RuleForm &form,
                 std::vector<std::pair<Query, Query>> &probes) const;
  void BanProbe(const RuleForm &form,
                absl::optional_ref<const RuleNoun> subject,
                std::string_view verb, absl::optional_ref<const RuleNoun> noun,
                const Pattern &pattern,
                std::vector<std::pair<Query, Query>> &probes) const;
  void OnlyProbes(const RuleForm &form,
                  std::vector<std::pair<Query, Query>> &probes) const;
  void InsteadProbes(const RuleForm &form,
                     std::vector<std::pair<Query, Query>> &probes) const;
  void DutyProbes(const RuleForm &form,
                  std::vector<std::pair<Query, Query>> &probes) const;
  void DutyProbe(const RuleForm &form, const RuleNoun &subject,
                 absl::Span<const RuleNoun> group,
                 std::vector<std::pair<Query, Query>> &probes) const;
  bool VerbsRelated(const RuleForm &first, const RuleForm &second) const;
  bool SubjectsMayMeet(const RuleForm &first, const RuleForm &second) const;
  bool ObjectsMayMeet(absl::optional_ref<const RuleNoun> first,
                      absl::optional_ref<const RuleNoun> second) const;

  absl::Span<const LogicRule> rules_;
  RuleSolver &solver_;
  Sentences read_;
  Kinds kinds_;
  RuleSet set_;
  int threads_;
};

}  // namespace groundrules

#endif  // GROUNDRULES_RULE_LOGIC_H_
