// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Wrong uses of a PerCpu, each below a comment with what clang says of it, and
// right ones, of which it says nothing (bedrock/per_cpu_refused_test.cc). No
// build compiles this.
#include <cstddef>
#include <string>

#include "absl/base/thread_annotations.h"
#include "bedrock/per_cpu.h"

namespace bedrock {

class User {
 public:
  void UseOwn() ABSL_EXCLUSIVE_LOCKS_REQUIRED(!texts_) {
    PerCpuLock text(texts_);
    *text += 'a';
    Help();
  }

  size_t Walk() const ABSL_EXCLUSIVE_LOCKS_REQUIRED(!texts_) {
    size_t all = 0;
    for (size_t i = 0; i < texts_.size(); ++i) {
      PerCpuLock text(texts_, i);
      all += text->size() + other_;
    }
    return all;
  }

  void UseTwo() ABSL_EXCLUSIVE_LOCKS_REQUIRED(!texts_) {
    PerCpuLock first(texts_);
    // refused: acquiring mutex 'texts_' requires negative capability
    // refused: acquiring mutex 'texts_' that is already held
    PerCpuLock second(texts_, 1);
    *first = *second;
  }

  void CallUser() ABSL_EXCLUSIVE_LOCKS_REQUIRED(!texts_) {
    PerCpuLock text(texts_);
    // refused: cannot call function 'UseOwn' while
    UseOwn();
  }

  // Other threads hold it, too.
  void WriteAnother() ABSL_EXCLUSIVE_LOCKS_REQUIRED(!texts_) {
    PerCpuLock text(texts_);
    // refused: requires holding mutex 'texts_' exclusively
    other_ = text->size();
  }

  void WriteAnotherInAWalk() ABSL_EXCLUSIVE_LOCKS_REQUIRED(!texts_) {
    for (size_t i = 0; i < texts_.size(); ++i) {
      PerCpuLock text(texts_, i);
      // refused: requires holding mutex 'texts_' exclusively
      other_ += text->size();
    }
  }

  void HelpWithout() {
    // refused: calling function 'Help' requires holding mutex
    Help();
  }

  const std::string &LetOut() ABSL_EXCLUSIVE_LOCKS_REQUIRED(!texts_) {
    PerCpuLock text(texts_);
    // refused: reference to stack memory
    return *text;
  }

 private:
  void Help() ABSL_SHARED_LOCKS_REQUIRED(texts_) {}

  PerCpu<std::string> texts_;
  size_t other_ ABSL_GUARDED_BY(texts_) = 0;
};

}  // namespace bedrock
