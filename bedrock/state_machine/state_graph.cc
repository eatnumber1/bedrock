// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/state_machine/state_graph.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/attributes.h"
#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/container/fixed_array.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/types/span.h"

namespace bedrock {
namespace {

// The states that can be reached from `after` through `within`.
absl::FixedArray<bool> Reached(const StateGraph &graph,
                               const Forever &forever) {
  absl::FixedArray<bool> reached(graph.states.size(), false);
  std::vector<size_t> left;
  auto reach = [&](size_t state) {
    if (!forever.within[state] || reached[state]) return;
    reached[state] = true;
    left.push_back(state);
  };
  for (size_t state = 0; state < graph.states.size(); ++state) {
    if (forever.after[state]) reach(state);
  }
  while (!left.empty()) {
    size_t state = left.back();
    left.pop_back();
    for (const GraphStep &step : graph.states[state].steps) reach(step.to);
  }
  return reached;
}

// The largest sets of the states `in` of which each can be reached from each
// other through the set: Tarjan's algorithm, without recursion.
class Circles {
 public:
  Circles(const StateGraph &graph ABSL_ATTRIBUTE_LIFETIME_BOUND,
          absl::Span<const bool> in ABSL_ATTRIBUTE_LIFETIME_BOUND)
      : graph_(graph), in_(in), marks_(graph.states.size()) {
    for (size_t state = 0; state < in.size(); ++state) {
      if (in[state] && marks_[state].order == 0) VisitFrom(state);
    }
  }

  const std::vector<std::vector<size_t>> &sets() const
      ABSL_ATTRIBUTE_LIFETIME_BOUND {
    return sets_;
  }

 private:
  struct Mark {
    size_t order = 0;   // when it was first seen, from 1
    size_t low = 0;     // the first seen that it is known to reach
    bool open = false;  // whether it is in open_
  };
  struct Visit {
    size_t state;
    size_t next_step = 0;
  };

  void Begin(size_t state) {
    ++seen_;
    marks_[state] = {.order = seen_, .low = seen_, .open = true};
    open_.push_back(state);
    visits_.push_back({.state = state});
  }

  void VisitFrom(size_t start) {
    Begin(start);
    while (!visits_.empty()) {
      Visit &visit = visits_.back();
      const std::vector<GraphStep> &steps = graph_.states[visit.state].steps;
      if (visit.next_step == steps.size()) {
        End(visit.state);
        continue;
      }
      size_t to = steps[visit.next_step++].to;
      if (!in_[to]) continue;
      if (marks_[to].order == 0) {
        Begin(to);
      } else if (marks_[to].open) {
        Lower(visit.state, marks_[to].order);
      }
    }
  }

  void Lower(size_t state, size_t low) {
    marks_[state].low = std::min(marks_[state].low, low);
  }

  void End(size_t state) {
    visits_.pop_back();
    if (!visits_.empty()) Lower(visits_.back().state, marks_[state].low);
    if (marks_[state].low != marks_[state].order) return;
    std::vector<size_t> &set = sets_.emplace_back();
    do {
      set.push_back(open_.back());
      marks_[open_.back()].open = false;
      open_.pop_back();
    } while (set.back() != state);
  }

  const StateGraph &graph_;
  absl::Span<const bool> in_;
  absl::FixedArray<Mark> marks_;
  std::vector<size_t> open_;
  std::vector<Visit> visits_;
  std::vector<std::vector<size_t>> sets_;
  size_t seen_ = 0;
};

// Whether a run that goes round all of `circle` does its duties: each has a
// step in it, or a state of it where it has none.
bool DoesItsDuties(const StateGraph &graph, const std::vector<size_t> &circle) {
  absl::btree_set<size_t> in(circle.begin(), circle.end());
  absl::btree_set<size_t> done;
  // In how many states of the circle each has a step.
  absl::btree_map<size_t, size_t> times;
  for (size_t state : circle) {
    absl::btree_set<size_t> here;
    for (const GraphStep &step : graph.states[state].steps) {
      // One that changes nothing is no step.
      if (!step.duty.has_value() || step.to == state) continue;
      here.insert(*step.duty);
      if (in.contains(step.to)) done.insert(*step.duty);
    }
    for (size_t duty : here) ++times[duty];
  }
  return absl::c_all_of(times, [&](const auto &duty) {
    return duty.second < circle.size() || done.contains(duty.first);
  });
}

}  // namespace

std::optional<size_t> FindForever(const StateGraph &graph,
                                  const Forever &forever) {
  absl::FixedArray<bool> reached = Reached(graph, forever);
  Circles circles(graph, reached);
  for (const std::vector<size_t> &circle : circles.sets()) {
    auto visited = absl::c_find_if(
        circle, [&](size_t state) { return forever.visits[state]; });
    if (visited != circle.end() && DoesItsDuties(graph, circle)) {
      return *visited;
    }
  }
  return std::nullopt;
}

std::string PathTo(const StateGraph &graph, size_t state) {
  std::vector<std::string> lines;
  for (std::optional<size_t> from = graph.states[state].from; from.has_value();
       from = graph.states[state].from) {
    auto step =
        absl::c_find_if(graph.states[*from].steps,
                        [&](const GraphStep &one) { return one.to == state; });
    lines.push_back(absl::StrCat("  ", step->name, " ", step->number, "\n"));
    state = *from;
  }
  absl::c_reverse(lines);
  return absl::StrJoin(lines, "");
}

}  // namespace bedrock
