// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Runs the queue with real threads. No proof: none of the whole queue was
// tried, as crux-llvm runs one thread. bedrock/line_proof/compute_line_test.cc
// proves which task starts, and the model in formal/compute_queue.tla has every
// order of the steps, but not the code.
#include "bedrock/compute_queue.h"

#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>

#include "absl/base/nullability.h"
#include "absl/cleanup/cleanup.h"
#include "absl/synchronization/notification.h"
#include "bedrock/blocking_pool.h"
#include "bedrock/compute_line.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/wrapper_calls.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::testing::Eq;
using ::testing::Le;

std::atomic<bool> g_no_threads = false;

}  // namespace

extern "C" {
int __real_pthread_attr_init(void *absl_nonnull attributes);
// The prototype of the function that the linker's --wrap calls instead.
decltype(__real_pthread_attr_init) __wrap_pthread_attr_init;

// The first call of Thread::Start. EAGAIN is what pthread_create(3) gives at a
// limit on threads.
int __wrap_pthread_attr_init(void *absl_nonnull attributes) {
  if (g_no_threads) {
    [[gnu::section("dcfs_wrappers"), gnu::used]] static constinit WrapperCalls
        calls asm("__dcfs_wrapper_calls_pthread_attr_init"){
            WrapperScope::kSuite, ""};
    calls.Fired();
    return EAGAIN;
  }
  return __real_pthread_attr_init(attributes);
}
}

namespace {

constexpr uint64_t kMemory = 100;
// Room for one more that is awaited than for others.
constexpr size_t kTasks = 2;
constexpr ComputeLimits kLimits = {
    ComputeLimit{.tasks = kTasks + 1, .bytes = 2 * kMemory},
    ComputeLimit{.tasks = kTasks, .bytes = kMemory},
    ComputeLimit{.tasks = kTasks, .bytes = kMemory}};

// A task in the background that runs until it is told to end.
struct Held {
  explicit Held(uint64_t bytes)
      : task(Urgency::kBackground, bytes, [this] {
          begun.Notify();
          may_end.WaitForNotification();
        }) {}

  absl::Notification begun;
  absl::Notification may_end;
  ComputeQueue::Task task;
};

// The pool has one thread and gets no more. While a Held has it, what the queue
// starts waits in the pool, and LacksThreads says whether there is any.
class ComputeQueueTest : public ::testing::Test {
 protected:
  void SetUp() override {
    g_no_threads = false;
    ASSERT_OK_AND_ASSIGN(pool_, BlockingPool::Create("pool"));
    g_no_threads = true;
  }

  absl_nullable std::unique_ptr<BlockingPool> pool_;
};

// In each, the queue goes first and waits for its tasks.

TEST_F(ComputeQueueTest, OneThatIsAwaitedNeedNotWaitForTheBackground) {
  Held held(kMemory);
  ComputeQueue::Task background(Urgency::kBackground, 1, [] {});
  ComputeQueue::Task awaited(Urgency::kAwaited, kMemory, [] {});
  ComputeQueue queue(*pool_, kLimits);
  queue.Submit(held.task);
  held.begun.WaitForNotification();
  queue.Submit(background);
  EXPECT_FALSE(pool_->LacksThreads());
  queue.Submit(awaited);
  EXPECT_TRUE(pool_->LacksThreads());
  held.may_end.Notify();
}

TEST_F(ComputeQueueTest, WhatIsWithdrawnMakesWay) {
  Held held(1);
  ComputeQueue::Task large(Urgency::kBackground, kMemory,
                           [] { ADD_FAILURE() << "it was withdrawn"; });
  ComputeQueue::Task small(Urgency::kBackground, 1, [] {});
  ComputeQueue queue(*pool_, kLimits);
  queue.Submit(held.task);
  held.begun.WaitForNotification();
  queue.Submit(large);
  queue.Submit(small);
  EXPECT_FALSE(pool_->LacksThreads());
  EXPECT_TRUE(queue.Withdraw(large));
  EXPECT_TRUE(pool_->LacksThreads());
  held.may_end.Notify();
}

TEST_F(ComputeQueueTest, WhatIsWithdrawnFromThePoolGivesItsRoomBack) {
  Held held(1);
  ComputeQueue::Task first(Urgency::kBackground, kMemory - 1,
                           [] { ADD_FAILURE() << "it was withdrawn"; });
  ComputeQueue::Task second(Urgency::kBackground, kMemory - 1, [] {});
  ComputeQueue queue(*pool_, kLimits);
  queue.Submit(held.task);
  held.begun.WaitForNotification();
  queue.Submit(first);
  EXPECT_TRUE(pool_->LacksThreads());
  EXPECT_TRUE(queue.Withdraw(first));
  EXPECT_FALSE(pool_->LacksThreads());
  queue.Submit(second);
  EXPECT_TRUE(pool_->LacksThreads());
  held.may_end.Notify();
}

// Another may even take its place, and does not change what room comes back.
TEST_F(ComputeQueueTest, ATaskMayGoWhenItsCallBegins) {
  std::optional<ComputeQueue::Task> task;
  Held held(1);
  ComputeQueue::Task beside(Urgency::kBackground, 1, [] {});
  ComputeQueue queue(*pool_, kLimits);
  queue.Submit(task.emplace(Urgency::kBackground, kMemory, [&task] {
    task.emplace(Urgency::kBackground, 0, [] {});
  }));
  queue.Submit(held.task);
  held.begun.WaitForNotification();
  queue.Submit(beside);
  EXPECT_TRUE(pool_->LacksThreads());
  held.may_end.Notify();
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

// Not for all the tasks that wait, which may be hours of them.
TEST_F(ComputeQueueTest, OthersGetTheOneThreadBetweenTwoTasks) {
  constexpr int kMany = 100;
  std::atomic<size_t> ran = 0;
  std::atomic<size_t> ran_before_awaited = 0;
  std::atomic<size_t> ran_before_call = 0;
  Held held(1);
  std::deque<ComputeQueue::Task> background;
  ComputeQueue::Task awaited(Urgency::kAwaited, 1,
                             [&] { ran_before_awaited.store(ran.load()); });
  BlockingPool::Work call([&] { ran_before_call.store(ran.load()); });
  {
    ComputeQueue queue(*pool_, kLimits);
    queue.Submit(held.task);
    held.begun.WaitForNotification();
    for (int i = 0; i < kMany; ++i) {
      queue.Submit(
          background.emplace_back(Urgency::kBackground, 1, [&] { ++ran; }));
    }
    queue.Submit(awaited);
    pool_->Submit(call);
    held.may_end.Notify();
  }
  // The pool has made its calls once it is gone.
  pool_.reset();
  EXPECT_THAT(ran_before_awaited.load(), Le(kTasks));
  EXPECT_THAT(ran_before_call.load(), Le(kTasks));
}

// With all the threads that it wants, the pool may have begun a call or not
// when it is withdrawn. It is the last: with a wrong count the queue never
// ends.
TEST_F(ComputeQueueTest, EachIsEitherWithdrawnOrRunsAlone) {
  constexpr int kTimes = 1000;
  g_no_threads = false;
  std::atomic<int> running = 0;
  std::atomic<int> ran = 0;
  int withdrawn = 0;
  std::deque<ComputeQueue::Task> tasks;
  {
    ComputeQueue queue(*pool_, kLimits);
    for (int i = 0; i < kTimes; ++i) {
      ComputeQueue::Task &task =
          tasks.emplace_back(Urgency::kBackground, kMemory, [&] {
            EXPECT_THAT(++running, Eq(1));
            ++ran;
            --running;
          });
      EXPECT_FALSE(queue.Withdraw(task));
      queue.Submit(task);
      // One that waits in the pool has a thread on its way.
      EXPECT_FALSE(pool_->LacksThreads());
      if (queue.Withdraw(task)) ++withdrawn;
    }
  }
  EXPECT_THAT(withdrawn + ran.load(), Eq(kTimes));
}

}  // namespace
}  // namespace bedrock
