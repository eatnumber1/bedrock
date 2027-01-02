// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What clang refuses is for per_cpu_refused_test.cc. That threads on two CPUs
// share no memory is a row that shared_memory.txt lacks.
//
// No proof tried: crux has no threads, and all that is left without them is an
// element of a vector.
#include "bedrock/per_cpu.h"

#include <sched.h>

#include <bit>
#include <cstddef>
#include <cstdint>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "absl/base/optimization.h"
#include "absl/container/btree_set.h"
#include "bedrock/cpu_set.h"
#include "bedrock/syscalls_process.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::testing::Eq;
using ::testing::Ge;
using ::testing::SizeIs;

// Kept free for a specialization.
template <typename T>
constexpr bool kIsDefined = requires { sizeof(PerCpu<T>); };
static_assert(kIsDefined<std::string>);
static_assert(!kIsDefined<int64_t>);

constexpr uint64_t kThreads = 4;
// chosen: enough for the threads to run at once.
constexpr uint64_t kTimes = 1000;

// Or CPUs that share no byte would still take the line from each other.
TEST(PerCpuTest, EachIndexHasACopyOnCacheLinesOfItsOwn) {
  // chosen: more than one.
  constexpr size_t kCopies = 3;
  PerCpu<std::string> texts(kCopies);
  absl::btree_set<uintptr_t> lines;
  for (size_t i = 0; i < texts.size(); ++i) {
    PerCpuLock text(std::as_const(texts), i);
    lines.insert(std::bit_cast<uintptr_t>(&*text) / ABSL_CACHELINE_SIZE);
  }
  EXPECT_THAT(lines, SizeIs(kCopies));
}

// The sum of what some threads add to `pairs` at once, one at a time.
uint64_t SumOfThreads(PerCpu<std::pair<uint64_t, uint64_t>> &pairs) {
  std::vector<std::thread> threads;
  threads.reserve(kThreads);
  for (uint64_t i = 0; i < kThreads; ++i) {
    threads.emplace_back([&pairs] {
      for (uint64_t times = 0; times < kTimes; ++times) {
        PerCpuLock pair(pairs);
        EXPECT_THAT(pair->first, Eq(pair->second));
        ++pair->first;
        ++pair->second;
      }
    });
  }
  for (std::thread &thread : threads) thread.join();
  uint64_t sum = 0;
  for (size_t i = 0; i < pairs.size(); ++i) sum += PerCpuLock(pairs, i)->first;
  return sum;
}

// The thread sanitizer sees a copy that two threads have at once. With one copy
// they always want the same.
TEST(PerCpuTest, ThreadsSeeEachCopyWholeAndLoseNothing) {
  PerCpu<std::pair<uint64_t, uint64_t>> one(1);
  EXPECT_THAT(SumOfThreads(one), Eq(kThreads * kTimes));
  PerCpu<std::pair<uint64_t, uint64_t>> one_for_each_cpu;
  // With fewer, threads on two CPUs would wait for each other.
  ASSERT_OK_AND_ASSIGN(cpu_set_t ours, syscalls::sched_getaffinity(0));
  size_t cpus = 0;
  for (uint64_t word : std::bit_cast<CpuSetWords>(ours)) {
    cpus += static_cast<size_t>(std::popcount(word));
  }
  EXPECT_THAT(one_for_each_cpu.size(), Ge(cpus));
  EXPECT_THAT(SumOfThreads(one_for_each_cpu), Eq(kThreads * kTimes));
}

}  // namespace
}  // namespace bedrock
