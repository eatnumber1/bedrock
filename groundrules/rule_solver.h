// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Z3 asked a question of propositional logic and of which time is before which,
// whose facts are named: when they cannot all hold, it says which named facts
// clash. The solver of bedrock/equivalence gives no core, so this starts Z3 its
// own way.
#ifndef GROUNDRULES_RULE_SOLVER_H_
#define GROUNDRULES_RULE_SOLVER_H_

#include <string>
#include <utility>
#include <vector>

#include "absl/status/statusor.h"

namespace groundrules {

enum class Possible { kYes, kNo, kUnknown };

// A fact of a question. The name is letters, digits and `_`, and starts with a
// letter; an empty name is a fact that is never named in a clash.
struct Assertion {
  std::string name;
  std::string formula;  // SMT-LIB, such as `(or a (not b))`
};

struct Question {
  std::vector<std::string> atoms;  // the names of its Boolean constants
  std::vector<std::string> times{};  // and of its integers, for `(< a b)`
  std::vector<Assertion> assertions;
};

struct SolverAnswer {
  Possible possible = Possible::kUnknown;
  // If kNo: the names of the assertions that cannot hold together, sorted and
  // minimized.
  std::vector<std::string> clash;
};

// Z3, on a question. Each question is a run of its own: the answer depends on
// the question only, and the work is bounded by a count of steps, not a clock.
class RuleSolver {
 public:
  explicit RuleSolver(std::string z3_path) : z3_path_(std::move(z3_path)) {}
  RuleSolver(const RuleSolver &) = delete;
  RuleSolver &operator=(const RuleSolver &) = delete;
  RuleSolver(RuleSolver &&) = delete;
  RuleSolver &operator=(RuleSolver &&) = delete;
  virtual ~RuleSolver() = default;  // tests put a fake in its place

  // Whether the assertions of `question` can all hold. A name that is not of
  // the stated form, or used twice, is refused before Z3 starts.
  // Several threads may ask at once.
  virtual absl::StatusOr<SolverAnswer> Ask(const Question &question);

 private:
  std::string z3_path_;
};

}  // namespace groundrules

#endif  // GROUNDRULES_RULE_SOLVER_H_
