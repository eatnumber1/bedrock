// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_PER_CPU_H_
#define BEDROCK_PER_CPU_H_

#include <algorithm>
#include <cstddef>
#include <thread>
#include <type_traits>
#include <vector>

#include "absl/base/attributes.h"
#include "absl/base/nullability.h"
#include "absl/base/optimization.h"
#include "absl/base/thread_annotations.h"
#include "absl/synchronization/mutex.h"
#include "bedrock/syscalls_process.h"

namespace bedrock {

// A copy of T for each CPU, each with a mutex, so that threads on different
// CPUs write no memory that they share. Only a PerCpuLock reaches them. It is
// for a tally that many add to and few read, and for a value that is read often
// and seldom written: per_cpu.md has both, and what this promises.
//
// A PerCpu of a number is not defined. That is kept free for a specialization
// over a restartable sequence, with an Add() and a Sum(); until then a tally is
// a struct.
template <typename T>
class PerCpu;

template <typename T>
class PerCpuLock;

template <typename T>
  requires(!std::is_arithmetic_v<T>)
class ABSL_LOCKABLE PerCpu<T> {
 public:
  // With a copy for each CPU that is online now.
  PerCpu() : PerCpu(CpuCount()) {}

  // With `copies`, at least one.
  explicit PerCpu(size_t copies) : copies_(copies) {}

  PerCpu(const PerCpu &) = delete;
  PerCpu &operator=(const PerCpu &) = delete;
  PerCpu(PerCpu &&) = delete;
  PerCpu &operator=(PerCpu &&) = delete;
  ~PerCpu() = default;

  // How many copies there are.
  size_t size() const { return copies_.size(); }

  // For an annotation that this is not held (bedrock/not_held.h).
  const PerCpu &operator!() const ABSL_ATTRIBUTE_LIFETIME_BOUND {
    return *this;
  }

 private:
  template <typename>
  friend class PerCpuLock;

  // How many CPUs are online now, or 1 where that is not known. libc++ asks
  // sysconf(_SC_NPROCESSORS_ONLN), which does not depend on the CPUs that this
  // thread may use.
  static size_t CpuCount() {
    return std::max(std::thread::hardware_concurrency(), 1U);
  }

  // Which copy is that of the CPU that this thread is on. It is one of them
  // also for a CPU past the last, and for the -1 of a failure. So two CPUs may
  // have one copy, which is harmless only because of its mutex: a restartable
  // sequence is one step for the threads of its own CPU alone. What has such a
  // sequence needs a copy for each CPU that there may ever be, and no modulo.
  size_t OfThisCpu() const {
    return static_cast<size_t>(syscalls::sched_getcpu()) % size();
  }

  // On cache lines of its own, or a CPU would slow down its neighbours.
  struct alignas(ABSL_CACHELINE_SIZE) Copy {
    mutable absl::Mutex mutex;
    T value ABSL_GUARDED_BY(mutex) = {};
  };

  // As many as at the start: a mutex never moves.
  std::vector<Copy> copies_;
};

// Has one copy of a PerCpu<T>, or of a const one if T is const, to itself as
// long as it lives. Others wait for it meanwhile, so that should be short. Who
// has one of a PerCpu takes no second one of it: that may be the same copy.
//
// To clang it holds the PerCpu shared, as threads on two CPUs hold it at once:
// it guards the copy that it gives, and nothing else may be written under it.
template <typename T>
class ABSL_SCOPED_LOCKABLE PerCpuLock {
  using Copies =
      std::conditional_t<std::is_const_v<T>,
                         const PerCpu<std::remove_const_t<T>>, PerCpu<T>>;

 public:
  // The copy of the CPU that this thread is on.
  explicit PerCpuLock(Copies &per_cpu) ABSL_SHARED_LOCK_FUNCTION(per_cpu)
      : PerCpuLock(per_cpu, per_cpu.OfThisCpu()) {}

  // The copy at `index`, which is less than size().
  PerCpuLock(Copies &per_cpu, size_t index) ABSL_SHARED_LOCK_FUNCTION(per_cpu)
      : copy_(per_cpu.copies_[index]), lock_(copy_.mutex) {}

  PerCpuLock(const PerCpuLock &) = delete;
  PerCpuLock &operator=(const PerCpuLock &) = delete;
  PerCpuLock(PerCpuLock &&) = delete;
  PerCpuLock &operator=(PerCpuLock &&) = delete;
  ~PerCpuLock() ABSL_UNLOCK_FUNCTION() = default;

  // clang does not know of these that `lock_` lives as long as this, nor that
  // the copy is this one's as long.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wlifetime-safety-lifetimebound-violation"
  T &operator*() const ABSL_ATTRIBUTE_LIFETIME_BOUND
      ABSL_NO_THREAD_SAFETY_ANALYSIS {
    return copy_.value;
  }
  T *absl_nonnull operator->() const ABSL_ATTRIBUTE_LIFETIME_BOUND
      ABSL_NO_THREAD_SAFETY_ANALYSIS {
    return &copy_.value;
  }
#pragma clang diagnostic pop

 private:
  std::conditional_t<std::is_const_v<T>, const typename Copies::Copy,
                     typename Copies::Copy> &copy_;
  absl::MutexLock lock_;
};

template <typename T, typename... Index>
PerCpuLock(PerCpu<T> &, Index...) -> PerCpuLock<T>;
template <typename T, typename... Index>
PerCpuLock(const PerCpu<T> &, Index...) -> PerCpuLock<const T>;

}  // namespace bedrock

#endif  // BEDROCK_PER_CPU_H_
