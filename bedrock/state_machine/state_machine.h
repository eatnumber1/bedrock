// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// A state machine in C++, and what has to hold of it whatever the order of its
// steps: README.md. A machine is a class with
//
//   struct State;  // with operator==, of every member, and AbslHashValue
//   // Each step that something can take in `state`, by any thread, the
//   // kernel, or a power cut.
//   std::vector<MachineStep<State>> StepsFrom(const State &state) const;
#ifndef BEDROCK_STATE_MACHINE_STATE_MACHINE_H_
#define BEDROCK_STATE_MACHINE_STATE_MACHINE_H_

#include <cstddef>
#include <optional>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/container/node_hash_map.h"
#include "absl/functional/any_invocable.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/types/span.h"
#include "bedrock/state_machine/state_graph.h"
#include "bedrock/state_machine/tla.h"
#include "bedrock/status.h"

namespace bedrock {

// The members as in GraphStep.
template <typename State>
struct MachineStep {
  std::string_view name;
  size_t number = 0;
  std::optional<size_t> duty = std::nullopt;
  State next;
};

// What has to hold. The name is for the report.
template <typename State>
struct MachineClaims {
  using Predicate = absl::AnyInvocable<bool(const State &) const>;

  // It holds in each state.
  struct Always {
    std::string_view name;
    Predicate holds;
  };
  // After each state where `from` holds comes one, or it is one, where `to`
  // does. TLA+: from ~> to.
  struct LeadsTo {
    std::string_view name;
    Predicate from;
    Predicate to;
  };
  // If `given` holds from some time on, so does `holds`.
  // TLA+: <>[]given => <>[]holds.
  struct Settles {
    std::string_view name;
    Predicate given;
    Predicate holds;
  };

  std::vector<Always> always = {};
  std::vector<LeadsTo> leads_to = {};
  std::vector<Settles> settles = {};
};

// The states that a machine can reach, and the steps between them.
template <typename State>
class ReachedStates {
 public:
  // From `start`, with all steps of `machine`. It stops with an error if more
  // than `most` states are found, or in the first where one of `always` does
  // not hold.
  template <typename Machine>
  absl::Status Reach(
      const Machine &machine, State start,
      absl::Span<const typename MachineClaims<State>::Always> always,
      size_t most) {
    NumberOf(std::move(start), std::nullopt);
    for (size_t state = 0; state < states_.size(); ++state) {
      if (states_.size() > most) {
        return ResourceExhaustedErrorBuilder()
               << "more than " << most << " states";
      }
      for (const auto &claim : always) {
        if (!claim.holds(*states_[state])) return Broken(claim.name, state);
      }
      std::vector<GraphStep> steps;
      for (MachineStep<State> &step : machine.StepsFrom(*states_[state])) {
        steps.push_back({.to = NumberOf(std::move(step.next), state),
                         .duty = step.duty,
                         .name = step.name,
                         .number = step.number});
      }
      graph_.states[state].steps = std::move(steps);
    }
    return absl::OkStatus();
  }

  size_t size() const { return states_.size(); }

  // All of it, and `claims`, in TLA+.
  TlaModule Tla(std::string_view name,
                const MachineClaims<State> &claims) const {
    std::vector<TlaClaim> tla;
    tla.reserve(claims.always.size() + claims.leads_to.size() +
                claims.settles.size());
    for (const auto &claim : claims.always) {
      tla.push_back({.kind = TlaClaim::Kind::kAlways,
                     .name = claim.name,
                     .first = {},
                     .then = Where(claim.holds, true)});
    }
    for (const auto &claim : claims.leads_to) {
      tla.push_back({.kind = TlaClaim::Kind::kLeadsTo,
                     .name = claim.name,
                     .first = Where(claim.from, true),
                     .then = Where(claim.to, true)});
    }
    for (const auto &claim : claims.settles) {
      tla.push_back({.kind = TlaClaim::Kind::kSettles,
                     .name = claim.name,
                     .first = Where(claim.given, true),
                     .then = Where(claim.holds, true)});
    }
    return TlaOf(name, graph_, tla);
  }

  // Whether `claim` holds, and is about some state.
  absl::Status Check(const MachineClaims<State>::LeadsTo &claim) const {
    return NeverForever(claim.name, claim.from,
                        {.within = Where(claim.to, false),
                         .after = Where(claim.from, true),
                         .visits = Everywhere()});
  }
  absl::Status Check(const MachineClaims<State>::Settles &claim) const {
    return NeverForever(claim.name, claim.given,
                        {.within = Where(claim.given, true),
                         .after = Everywhere(),
                         .visits = Where(claim.holds, false)});
  }

 private:
  // The number of `state`, a new one if it has none. `from` is the state with
  // the step to it.
  size_t NumberOf(State state, std::optional<size_t> from) {
    auto [found, is_new] =
        numbers_.try_emplace(std::move(state), states_.size());
    if (is_new) {
      states_.push_back(&found->first);
      graph_.states.push_back({.from = from});
    }
    return found->second;
  }

  // `about` is where the claim says something.
  absl::Status NeverForever(std::string_view name,
                            const MachineClaims<State>::Predicate &about,
                            const Forever &forever) const {
    if (!absl::c_linear_search(Where(about, true), true)) {
      return FailedPreconditionErrorBuilder()
             << name << " is about no state that is reached";
    }
    std::optional<size_t> state = FindForever(graph_, forever);
    return state.has_value() ? Broken(name, *state) : absl::OkStatus();
  }

  absl::Status Broken(std::string_view name, size_t state) const {
    return FailedPreconditionErrorBuilder()
           << name << " does not hold after these steps:\n"
           << PathTo(graph_, state);
  }

  std::vector<bool> Everywhere() const {
    return std::vector<bool>(states_.size(), true);
  }

  // The states where `holds` says `value`.
  std::vector<bool> Where(const MachineClaims<State>::Predicate &holds,
                          bool value) const {
    std::vector<bool> result;
    result.reserve(states_.size());
    for (const State *state : states_) result.push_back(holds(*state) == value);
    return result;
  }

  StateGraph graph_;
  // The keys must keep their address: `states_` has it.
  absl::node_hash_map<State, size_t> numbers_;
  std::vector<const State *> states_;
};

// Goes through every state that `machine` can reach from `start`. How many
// there are, or FailedPrecondition with the name of a claim that does not hold
// and the steps to where it does not, or that is about the end of no state that
// is reached. Only `most` states: ResourceExhausted if
// there are more.
template <typename Machine, typename State = Machine::State>
absl::StatusOr<size_t> CheckMachine(const Machine &machine,
                                    std::type_identity_t<State> start,
                                    const MachineClaims<State> &claims,
                                    size_t most) {
  ReachedStates<State> reached;
  RETURN_IF_ERROR(
      reached.Reach(machine, std::move(start), claims.always, most));
  for (const auto &claim : claims.leads_to) {
    RETURN_IF_ERROR(reached.Check(claim));
  }
  for (const auto &claim : claims.settles) {
    RETURN_IF_ERROR(reached.Check(claim));
  }
  return reached.size();
}

// The states and `claims` of `machine` as the TLA+ module `name`, for TLC to
// judge. The arguments are CheckMachine's.
template <typename Machine, typename State = Machine::State>
absl::StatusOr<TlaModule> MachineTla(std::string_view name,
                                     const Machine &machine,
                                     std::type_identity_t<State> start,
                                     const MachineClaims<State> &claims,
                                     size_t most) {
  ReachedStates<State> reached;
  RETURN_IF_ERROR(reached.Reach(machine, std::move(start), {}, most));
  return reached.Tla(name, claims);
}

}  // namespace bedrock

#endif  // BEDROCK_STATE_MACHINE_STATE_MACHINE_H_
