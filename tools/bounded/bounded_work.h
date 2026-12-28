// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef DCFS_TOOLS_BOUNDED_BOUNDED_WORK_H_
#define DCFS_TOOLS_BOUNDED_BOUNDED_WORK_H_

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "absl/container/btree_map.h"
#include "absl/status/statusor.h"
#include "tools/blocking/blocking_calls.h"

namespace dcfs {

// What work_plugin.cc says of one function.
struct Work {
  struct Problem {
    std::string kind;
    std::string place;
  };
  struct Call {
    double times = 0;
    std::string place;
    std::vector<std::string> callees;  // One of these.
  };

  // At most how many instructions a call of it runs, less what it calls.
  double steps = 0;
  std::string file;  // The one that was compiled.
  std::vector<Problem> problems;
  std::vector<Call> calls;
  // Each coroutine that it makes: what destroys that, and no place.
  std::vector<Call> makes;
};

// The functions of a program by their symbols.
using WorkOfProgram = absl::btree_map<std::string, Work>;

// Reads the lines of work_plugin.cc.
absl::StatusOr<WorkOfProgram> ReadWork(std::string_view lines);

// Why the work of a coroutine between two waits is not proved to be bounded.
struct Unbounded {
  std::string coroutine;  // The plain name of one that has it.
  std::string cause;      // `loop in FUNCTION`, or a function nobody has read.
  // Each call on the way, from the coroutine's, and the place of the cause.
  std::vector<std::string> path;
  size_t others = 0;  // How many more coroutines have it.
};

struct BoundedReport {
  // At most how many instructions each coroutine runs between two waits, by its
  // plain name, where no cause below says otherwise.
  absl::btree_map<std::string, double> steps;
  std::vector<Unbounded> unbounded;
};

// Follows the calls of each coroutine. One that is `never` or `accept` in
// `known` is a step, and is not followed. A coroutine that runs more than
// `most_steps` has a cause of its own, `COROUTINE -> too many steps`.
BoundedReport FindUnboundedWork(WorkOfProgram program, const KnownCalls &known,
                                double most_steps);

// The report as text, which tools/blocking/report.h reads.
std::string ReportText(const BoundedReport &report);

}  // namespace dcfs

#endif  // DCFS_TOOLS_BOUNDED_BOUNDED_WORK_H_
