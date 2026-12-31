// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/equivalence/solver.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <string>
#include <string_view>

#include "absl/container/flat_hash_map.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/synchronization/mutex.h"
#include "bedrock/status.h"
#include "bedrock/subprocess.h"

namespace bedrock {

namespace {

// chosen: most questions of zlib take far less than the short one.
constexpr int kStepsOfShort = 5'000'000;

constexpr std::string_view kDigits = "0123456789";
constexpr std::string_view kLetters =
    "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
// With the #, as #x10 is no name.
constexpr std::string_view kOfName =
    "0123456789_#abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";

// Whether `name` is a letter and a number, such as t17.
bool IsNumbered(std::string_view name) {
  return name.size() > 1 && absl::StrContains(kLetters, name[0]) &&
         name.find_first_not_of(kDigits, 1) == std::string_view::npos;
}

// `text` with each such name numbered by where it comes first, and without
// comments. So a question is the same one whatever its terms were numbered
// before.
std::string InOwnNumbers(std::string_view text) {
  std::string out;
  absl::flat_hash_map<std::string_view, size_t> numbers;
  while (!text.empty()) {
    if (text[0] == ';') {
      text.remove_prefix(std::min(text.find('\n'), text.size()));
      continue;
    }
    // What is of no name is told as it is.
    size_t size = std::max(
        size_t{1}, std::min(text.find_first_not_of(kOfName), text.size()));
    std::string_view name = text.substr(0, size);
    text.remove_prefix(size);
    if (IsNumbered(name)) {
      size_t number = numbers.emplace(name, numbers.size()).first->second;
      absl::StrAppend(&out, name.substr(0, 1), number);
    } else {
      absl::StrAppend(&out, name);
    }
  }
  return out;
}

}  // namespace

absl::StatusOr<Answer> Solver::Ask(const std::string &question, Effort effort) {
  std::string input =
      absl::StrCat("(set-option :rlimit ",
                   effort == Effort::kShort ? kStepsOfShort : steps_of_long_,
                   ")\n", InOwnNumbers(question));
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
