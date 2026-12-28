// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Runs the queue with real threads. No proof: none of the whole queue was
// tried, as crux-llvm runs one thread. bedrock/line_proof/compute_line_test.cc
// proves which task starts, and the model in formal/compute_queue.tla has every
// order of the steps, but not the code.
#include "bedrock/compute_queue.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <utility>

#include "absl/base/nullability.h"
#include "absl/cleanup/cleanup.h"
#include "absl/synchronization/notification.h"
#include "bedrock/blocking_pool.h"
#include "bedrock/compute_line.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::testing::Eq;
using ::testing::Le;

constexpr uint64_t kMemory = 100;
// Room for one more that is awaited than for others.
constexpr size_t kTasks = 2;
constexpr ComputeLimits kLimits = {
    ComputeLimit{.tasks = kTasks + 1, .bytes = 2 * kMemory},
    ComputeLimit{.tasks = kTasks, .bytes = kMemory},
    ComputeLimit{.tasks = kTasks, .bytes = kMemory}};

class ComputeQueueTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ASSERT_OK_AND_ASSIGN(pool_, BlockingPool::Create("pool"));
  }

  absl_nullable std::unique_ptr<BlockingPool> pool_;
};

// In each, the queue goes first and waits for its tasks.

TEST_F(ComputeQueueTest, AllRunAndNeverTooManyTogether) {
  constexpr int kMany = 1000;
  std::atomic<size_t> running = 0;
  std::atomic<size_t> most = 0;
  std::atomic<int> ran = 0;
  std::deque<ComputeQueue::Task> tasks;
  {
    ComputeQueue queue(*pool_, kLimits);
    for (int i = 0; i < kMany; ++i) {
      queue.Submit(tasks.emplace_back(Urgency::kBackground, 1, [&] {
        size_t now = ++running;
        size_t before = most;
        while (before < now && !most.compare_exchange_weak(before, now)) {
        }
        ++ran;
        --running;
      }));
    }
  }
  EXPECT_THAT(ran.load(), Eq(kMany));
  EXPECT_THAT(most.load(), Le(kTasks));
}

TEST_F(ComputeQueueTest, OneThatIsAwaitedNeedNotWaitForTheBackground) {
  absl::Notification awaited_ran;
  std::deque<ComputeQueue::Task> tasks;
  ComputeQueue::Task awaited(Urgency::kAwaited, kMemory,
                             [&] { awaited_ran.Notify(); });
  ComputeQueue queue(*pool_, kLimits);
  for (size_t i = 0; i < 2 * kTasks; ++i) {
    queue.Submit(tasks.emplace_back(
        Urgency::kBackground, 1, [&] { awaited_ran.WaitForNotification(); }));
  }
  queue.Submit(awaited);
}

TEST_F(ComputeQueueTest, WhatIsWithdrawnMakesWay) {
  absl::Notification small_ran;
  ComputeQueue::Task runs(Urgency::kBackground, 1,
                          [&] { small_ran.WaitForNotification(); });
  ComputeQueue::Task large(Urgency::kBackground, kMemory,
                           [] { ADD_FAILURE() << "it was withdrawn"; });
  ComputeQueue::Task small(Urgency::kBackground, 1,
                           [&] { small_ran.Notify(); });
  ComputeQueue queue(*pool_, kLimits);
  EXPECT_FALSE(queue.Withdraw(large));
  queue.Submit(runs);
  queue.Submit(large);
  queue.Submit(small);
  EXPECT_FALSE(small_ran.HasBeenNotified());
  EXPECT_TRUE(queue.Withdraw(large));
}

// Whether the pool has begun each task or not, its room comes back.
TEST_F(ComputeQueueTest, WhatIsWithdrawnFromThePoolGivesItsRoomBack) {
  constexpr int kTimes = 1000;
  std::atomic<int> ran = 0;
  int withdrawn = 0;
  std::deque<ComputeQueue::Task> tasks;
  {
    ComputeQueue queue(*pool_, kLimits);
    for (int i = 0; i < kTimes; ++i) {
      ComputeQueue::Task &task =
          tasks.emplace_back(Urgency::kBackground, kMemory, [&] { ++ran; });
      queue.Submit(task);
      if (queue.Withdraw(task)) ++withdrawn;
    }
  }
  EXPECT_THAT(withdrawn + ran.load(), Eq(kTimes));
}

TEST_F(ComputeQueueTest, ATaskMayGoWhenItsCallBegins) {
  std::optional<ComputeQueue::Task> task;
  auto text = std::make_unique<int>(1);
  ComputeQueue queue(*pool_, kLimits);
  queue.Submit(
      task.emplace(Urgency::kAwaited, 1, [&task, held = std::move(text)] {
        task.reset();
        EXPECT_THAT(*held, Eq(1));
      }));
}

TEST_F(ComputeQueueTest, WhatACallHoldsIsGoneBeforeItsRoomIsGiven) {
  absl::Notification gone;
  ComputeQueue::Task first(
      Urgency::kBackground, kMemory,
      [held = absl::MakeCleanup([&] { gone.Notify(); })] {});
  ComputeQueue::Task second(Urgency::kBackground, kMemory,
                            [&] { EXPECT_TRUE(gone.HasBeenNotified()); });
  ComputeQueue queue(*pool_, kLimits);
  queue.Submit(first);
  queue.Submit(second);
}

}  // namespace
}  // namespace bedrock
