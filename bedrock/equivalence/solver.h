// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_EQUIVALENCE_SOLVER_H_
#define BEDROCK_EQUIVALENCE_SOLVER_H_

#include <string>
#include <string_view>
#include <utility>

#include "absl/base/thread_annotations.h"
#include "absl/container/flat_hash_map.h"
#include "absl/status/statusor.h"
#include "absl/synchronization/mutex.h"

namespace bedrock {

// What `!mutex_` below, for -Wthread-safety-negative, needs: an operator! that
// answers the mutex itself, which absl::Mutex lacks. Nothing calls it.
const absl::Mutex &operator!(const absl::Mutex &mutex);

enum class Answer { kHolds, kFails, kUnknown };
// Of something that fails if both do, where `a` is known not to hold: there is
// a case if both have one.
constexpr Answer IfBothFail(Answer a, Answer b) {
  if (b == Answer::kHolds) return b;
  return a == Answer::kUnknown ? a : b;
}
enum class Effort { kShort, kLong };

// Z3. Any number of threads may ask.
class Solver {
 public:
  // chosen: a long question of zlib that has an answer takes 5 to 33 million.
  static constexpr int kStepsOfLong = 100'000'000;

  explicit Solver(std::string path, int steps_of_long = kStepsOfLong)
      : path_(std::move(path)), steps_of_long_(steps_of_long) {}
  Solver(const Solver &) = delete;
  Solver &operator=(const Solver &) = delete;
  Solver(Solver &&) = delete;
  Solver &operator=(Solver &&) = delete;
  virtual ~Solver() = default;

  // Whether nothing makes the assertions of `question` true. The answer is the
  // same each time: what bounds the work is a count of steps, not a clock.
  virtual absl::StatusOr<Answer> Ask(const std::string &question, Effort effort)
      ABSL_EXCLUSIVE_LOCKS_REQUIRED(!mutex_);

  int questions() const ABSL_EXCLUSIVE_LOCKS_REQUIRED(!mutex_);

 private:
  std::string path_;
  int steps_of_long_;
  mutable absl::Mutex mutex_;
  absl::flat_hash_map<std::string, Answer> known_ ABSL_GUARDED_BY(mutex_);
};

}  // namespace bedrock

#endif  // BEDROCK_EQUIVALENCE_SOLVER_H_
