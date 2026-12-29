// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/state_machine/tla.h"

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/types/span.h"
#include "bedrock/state_machine/state_graph.h"

namespace bedrock {
namespace {

// `state \in {...}`, of the states where `holds` is true, or `state \notin` the
// others, whichever is shorter.
std::string In(const std::vector<bool> &holds) {
  size_t true_ones = 0;
  for (bool one : holds) true_ones += one ? 1 : 0;
  bool few = true_ones <= holds.size() / 2;
  std::vector<size_t> states;
  for (size_t state = 0; state < holds.size(); ++state) {
    if (holds[state] == few) states.push_back(state + 1);
  }
  return absl::StrCat("(state ", few ? R"(\in)" : R"(\notin)", " {",
                      absl::StrJoin(states, ","), "})");
}

std::string Formula(const TlaClaim &claim) {
  switch (claim.kind) {
    case TlaClaim::Kind::kAlways:
      return absl::StrCat("[]", In(claim.then));
    case TlaClaim::Kind::kLeadsTo:
      return absl::StrCat(In(claim.first), " ~> ", In(claim.then));
    case TlaClaim::Kind::kSettles:
      return absl::StrCat("<>[]", In(claim.first), " => <>[]", In(claim.then));
  }
}

}  // namespace

TlaModule TlaOf(std::string_view name, const StateGraph &graph,
                absl::Span<const TlaClaim> claims) {
  // A step is where it goes and its duty, from 1, or 0 for none.
  size_t duties = 0;
  std::vector<std::string> rows;
  rows.reserve(graph.states.size());
  for (const StateGraph::Node &state : graph.states) {
    std::vector<std::string> steps;
    steps.reserve(state.steps.size());
    for (const GraphStep &step : state.steps) {
      size_t duty = step.duty.has_value() ? *step.duty + 1 : 0;
      duties = std::max(duties, duty);
      steps.push_back(absl::StrCat("<<", step.to + 1, ",", duty, ">>"));
    }
    rows.push_back(absl::StrCat("  {", absl::StrJoin(steps, ","), "}"));
  }
  constexpr std::string_view kRest = R"(>>
Take(duty) == \E step \in Steps[state] :
  step[2] = duty /\ state' = step[1]
Next == \E duty \in 0..Duties : Take(duty)
Spec == state = 1 /\ [][Next]_state
  /\ \A duty \in 1..Duties : WF_state(Take(duty))
)";
  TlaModule result = {
      .module =
          absl::StrCat("---- MODULE ", name, " ----\n",
                       "EXTENDS Naturals\nVARIABLE state\nDuties == ", duties,
                       "\n(* From each state, where a step goes and which "
                       "duty it is. *)\nSteps == <<\n",
                       absl::StrJoin(rows, ",\n"), "\n", kRest),
      .config = "SPECIFICATION Spec\nCHECK_DEADLOCK FALSE\nPROPERTIES\n"};
  for (size_t i = 0; i < claims.size(); ++i) {
    // Two claims may have one name.
    std::string unique = absl::StrCat(claims[i].name, "_", i);
    absl::StrAppend(&result.module, unique, " == ", Formula(claims[i]), "\n");
    absl::StrAppend(&result.config, "  ", unique, "\n");
  }
  absl::StrAppend(&result.module, "====\n");
  return result;
}

}  // namespace bedrock
