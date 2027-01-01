// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What the requests of a program share, from the facts of all its files: each
// field that a root type reaches, and each variable with static storage, that
// is neither const nor a lock and may be written while the program serves. What
// cannot be followed too.
#ifndef BEDROCK_TOOLS_SHARED_STATE_JUDGE_H_
#define BEDROCK_TOOLS_SHARED_STATE_JUDGE_H_

#include <string>
#include <vector>

#include "absl/status/statusor.h"
#include "tools/shared_state/facts.h"

namespace bedrock {

struct ServingProgram {
  std::string serving;             // the function that serves, qualified
  std::vector<std::string> roots;  // the types whose objects requests share
  std::vector<std::string> locks = {};  // the project's own, by their types
};

struct SharedFinding {
  std::string name;  // of the field, the variable or the function
  std::string kind;  // guarded and atomic are right, any other is a mistake
  std::string why;   // for a person
  // Where it is in memory. None for a function, a base and a root, and for a
  // variable whose type no file defines; more than one as in index.h.
  std::vector<Layout> layouts = {};
};

// The findings, sorted. An error when the program is not the one of the facts:
// no such root, no such call from outside, or a lock that guards nothing.
absl::StatusOr<std::vector<SharedFinding>> Judge(const FactLines &facts,
                                                 const ServingProgram &program);

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_SHARED_STATE_JUDGE_H_
