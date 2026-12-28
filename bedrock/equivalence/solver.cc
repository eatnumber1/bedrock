// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/equivalence/solver.h"

#include <array>
#include <cstddef>
#include <string>

#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/synchronization/mutex.h"
#include "bedrock/status.h"
#include "bedrock/subprocess.h"

namespace bedrock {

namespace {

// chosen: most questions of zlib take far less than the short one.
constexpr int kStepsOfShort = 5'000'000;

}  // namespace

absl::StatusOr<Answer> Solver::Ask(const std::string &question, Effort effort) {
  std::string input =
      absl::StrCat("(set-option :rlimit ",
                   effort == Effort::kShort ? kStepsOfShort : steps_of_long_,
                   ")\n", question);
  {
    absl::MutexLock lock(mutex_);
    if (auto found = known_.find(input); found != known_.end()) {
      return found->second;
    }
  }
  std::array<std::string, 2> argv = {path_, "-in"};
  ASSIGN_OR_RETURN(ProgramRun run,
                   RunProgram(path_, argv, Capture::kOutput, {.input = input}));
  Answer answer = Answer::kUnknown;
  if (run.output == "unsat\n") {
    answer = Answer::kHolds;
  } else if (run.output == "sat\n") {
    answer = Answer::kFails;
  } else if (!run.output.starts_with("unknown")) {
    // chosen: its first errors; the input has a line for each term.
    constexpr size_t kMostShown = 500;
    return InternalErrorBuilder()
           << "Z3 says: " << run.output.substr(0, kMostShown) << "\nto\n"
           << input;
  }
  absl::MutexLock lock(mutex_);
  known_.emplace(input, answer);
  return answer;
}

int Solver::questions() const {
  absl::MutexLock lock(mutex_);
  return static_cast<int>(known_.size());
}

}  // namespace bedrock
