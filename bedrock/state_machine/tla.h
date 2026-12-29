// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// A machine's states and claims in TLA+, so that TLC judges the claims too: it
// is trusted, and shares no code with FindForever.
#ifndef BEDROCK_STATE_MACHINE_TLA_H_
#define BEDROCK_STATE_MACHINE_TLA_H_

#include <string>
#include <string_view>
#include <vector>

#include "absl/types/span.h"
#include "bedrock/state_machine/state_graph.h"

namespace bedrock {

// The states where the parts of a claim hold (MachineClaims): a value for each.
struct TlaClaim {
  enum class Kind {
    kAlways,   // `then`; `first` is empty
    kLeadsTo,  // `first` ~> `then`
    kSettles,  // <>[]`first` => <>[]`then`
  };
  Kind kind;
  std::string_view name;
  std::vector<bool> first;
  std::vector<bool> then;
};

struct TlaModule {
  std::string module;  // the text of NAME.tla
  std::string config;  // of NAME.cfg
};

// The state is a number, from 1, and 1 is the start.
TlaModule TlaOf(std::string_view name, const StateGraph &graph,
                absl::Span<const TlaClaim> claims);

}  // namespace bedrock

#endif  // BEDROCK_STATE_MACHINE_TLA_H_
