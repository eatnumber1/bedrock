// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// FindForever in every graph of three states and two duties.
//
// No proof: crux was tried on FindForever in a graph of two states with one
// step that may be there, and gave no answer in 100 s.
#include "bedrock/state_machine/state_graph.h"

#include <array>
#include <cstddef>
#include <optional>
#include <vector>

#include "gtest/gtest.h"

namespace bedrock {
namespace {

constexpr size_t kStates = 3;
constexpr size_t kDuties = 2;

// A set of states has a bit for each.
using Set = size_t;
constexpr Set kAll = (1U << kStates) - 1;

bool Has(Set set, size_t state) { return ((set >> state) & 1) != 0; }

std::vector<bool> Bits(Set set) {
  std::vector<bool> bits;
  bits.reserve(kStates);
  for (size_t state = 0; state < kStates; ++state) {
    bits.push_back(Has(set, state));
  }
  return bits;
}

// Between two states there is no step, one without a duty, or one with one of
// kDuties. `code` has a digit for each pair, and the last says whether state 1
// has a step to itself, a duty.
constexpr size_t kKinds = 2 + kDuties;
constexpr size_t kPairs = kStates * (kStates - 1);

size_t Codes() {
  size_t codes = 2;
  for (size_t pair = 0; pair < kPairs; ++pair) codes *= kKinds;
  return codes;
}

StateGraph Graph(size_t code) {
  StateGraph graph;
  graph.states.resize(kStates);
  for (size_t from = 0; from < kStates; ++from) {
    for (size_t to = 0; to < kStates; ++to) {
      if (from == to) continue;
      size_t kind = code % kKinds;
      code /= kKinds;
      if (kind == 0) continue;
      graph.states[from].steps.push_back(
          {.to = to,
           .duty = kind == 1 ? std::nullopt : std::optional(kind - 2),
           .name = ""});
    }
  }
  if (code != 0) {
    graph.states[1].steps.push_back({.to = 1, .duty = 0, .name = ""});
  }
  return graph;
}

// What can be reached from `start` through `within`.
Set ReachedFrom(const StateGraph &graph, size_t start, Set within) {
  Set reached = within & (1U << start);
  for (size_t round = 0; round < kStates; ++round) {
    for (size_t from = 0; from < kStates; ++from) {
      if (!Has(reached, from)) continue;
      for (const GraphStep &step : graph.states[from].steps) {
        reached |= within & (1U << step.to);
      }
    }
  }
  return reached;
}

using Duties = std::array<bool, kDuties>;

// The duties of the steps from `from` to one of `to`.
Duties DutiesFrom(const StateGraph &graph, size_t from, Set to) {
  Duties duties = {};
  for (const GraphStep &step : graph.states[from].steps) {
    if (step.duty.has_value() && step.to != from && Has(to, step.to)) {
      duties.at(*step.duty) = true;
    }
  }
  return duties;
}

// Whether a run may visit the states of `set` again and again, and no other:
// each is reached from each, and each duty that is always there is done.
bool MayBeForever(const StateGraph &graph, Set set) {
  Duties done = {};
  Duties always = {true, true};
  for (size_t from = 0; from < kStates; ++from) {
    if (!Has(set, from)) continue;
    if (ReachedFrom(graph, from, set) != set) return false;
    Duties inside = DutiesFrom(graph, from, set);
    Duties all = DutiesFrom(graph, from, kAll);
    for (size_t duty = 0; duty < kDuties; ++duty) {
      done.at(duty) |= inside.at(duty);
      always.at(duty) &= all.at(duty);
    }
  }
  return (done[0] || !always[0]) && (done[1] || !always[1]);
}

// The states that some run from state 0 through `within` visits again and
// again.
Set Again(const StateGraph &graph, Set within) {
  Set reached = ReachedFrom(graph, 0, within);
  Set again = 0;
  for (Set set = 1; set <= kAll; ++set) {
    if ((set & ~reached) == 0 && MayBeForever(graph, set)) again |= set;
  }
  return again;
}

// FindForever's answer for each set of `visits`.
void ExpectFound(const StateGraph &graph, Set within) {
  Set again = Again(graph, within);
  for (Set visits = 0; visits <= kAll; ++visits) {
    std::optional<size_t> found = FindForever(
        graph,
        {.within = Bits(within), .after = Bits(1), .visits = Bits(visits)});
    ASSERT_EQ(found.has_value(), (again & visits) != 0) << visits;
    ASSERT_TRUE(!found.has_value() || Has(again & visits, *found)) << visits;
  }
}

TEST(FindForeverTest, FindsARunInEveryGraphThatHasOne) {
  for (size_t code = 0; code < Codes(); ++code) {
    // All states, without the last, and without the one that comes after.
    for (Set within : {kAll, kAll >> 1, kAll - 1}) {
      ASSERT_NO_FATAL_FAILURE(ExpectFound(Graph(code), within))
          << "graph " << code << " within " << within;
    }
  }
}

}  // namespace
}  // namespace bedrock
