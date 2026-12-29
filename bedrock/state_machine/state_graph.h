// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The states that a state machine (state_machine.h) can reach, by number, and
// the search in them for what goes on for ever.
#ifndef BEDROCK_STATE_MACHINE_STATE_GRAPH_H_
#define BEDROCK_STATE_MACHINE_STATE_GRAPH_H_

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace bedrock {

// A step from a state.
struct GraphStep {
  size_t to = 0;
  // Steps with the same number are one duty: while there is one from every
  // state, one of them is taken in the end (TLA+'s weak fairness). A step with
  // none need never be taken.
  std::optional<size_t> duty = std::nullopt;
  // Whose step it is, for a report: `name` of `number`.
  std::string_view name;
  size_t number = 0;
};

struct StateGraph {
  // Of each state, and `from`, by which a search first came to it: no value for
  // a start.
  struct Node {
    std::vector<GraphStep> steps = {};
    std::optional<size_t> from = std::nullopt;
  };
  std::vector<Node> states;
};

// A run that stays in states `within` for ever, does all its duties, and comes
// again and again to one that `visits` has: a state of it that can be reached
// from one that `after` has, through states `within`. A run may also stop where
// it has no duty. Each vector has a value for each state.
struct Forever {
  std::vector<bool> within;
  std::vector<bool> after;
  std::vector<bool> visits;
};
std::optional<size_t> FindForever(const StateGraph &graph,
                                  const Forever &forever);

// The steps from a start to `state`, a line for each.
std::string PathTo(const StateGraph &graph, size_t state);

}  // namespace bedrock

#endif  // BEDROCK_STATE_MACHINE_STATE_GRAPH_H_
