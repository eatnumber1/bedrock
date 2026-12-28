// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Runs the pool with real threads. No proof can: crux runs one thread. The
// model in formal/blocking_pool.tla has every order of the steps, but not the
// code, and bedrock/list_proof/intrusive_list_test.cc proves the list alone.
#include "bedrock/blocking_pool.h"

#include <bits/pthreadtypes.h>
#include <pthread.h>
#include <sys/types.h>

#include <atomic>
#include <cstddef>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/nullability.h"
#include "absl/functional/function_ref.h"
#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/synchronization/barrier.h"
#include "absl/synchronization/blocking_counter.h"
#include "absl/synchronization/mutex.h"
#include "absl/synchronization/notification.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/thread.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::StatusIs;
using ::testing::Eq;
using ::testing::Gt;

TEST(BlockingPoolTest, ManyCallsCanWaitForOneThatComesAfterThem) {
  constexpr int kWaiting = 100;
  absl::Notification last_ran;
  absl::BlockingCounter returned(kWaiting);
  std::deque<BlockingPool::Work> waiting;
  ASSERT_OK_AND_ASSIGN(std::unique_ptr<BlockingPool> pool,
                       BlockingPool::Create("pool"));
  for (int i = 0; i < kWaiting; ++i) {
    pool->Submit(waiting.emplace_back([&] {
      last_ran.WaitForNotification();
      returned.DecrementCount();
    }));
  }
  BlockingPool::Work last([&] { last_ran.Notify(); });
  pool->Submit(last);
  returned.Wait();
}

TEST(BlockingPoolTest, TheDestructorWaitsForWhatWasSubmitted) {
  constexpr int kWaiting = 20;
  std::atomic<int> ran = 0;
  absl::Notification last_ran;
  std::deque<BlockingPool::Work> works;
  {
    ASSERT_OK_AND_ASSIGN(std::unique_ptr<BlockingPool> pool,
                         BlockingPool::Create("pool"));
    for (int i = 0; i < kWaiting; ++i) {
      pool->Submit(works.emplace_back([&] {
        last_ran.WaitForNotification();
        ++ran;
      }));
    }
    pool->Submit(works.emplace_back([&] { last_ran.Notify(); }));
  }
  EXPECT_THAT(ran.load(), Eq(kWaiting));
}

TEST(BlockingPoolTest, AWorkMayGoWhenItsCallBegins) {
  absl::Notification ran;
  std::optional<BlockingPool::Work> work;
  std::string text = "what the call holds, too long to be in its string itself";
  work.emplace([&, held = text] {
    work.reset();
    EXPECT_THAT(held, Eq(text));
    ran.Notify();
  });
  ASSERT_OK_AND_ASSIGN(std::unique_ptr<BlockingPool> pool,
                       BlockingPool::Create("pool"));
  pool->Submit(*work);
  ran.WaitForNotification();
}

TEST(BlockingPoolTest, WhatHasBegunIsNotWithdrawn) {
  absl::Notification begun;
  absl::Notification go_on;
  BlockingPool::Work work([&] {
    begun.Notify();
    go_on.WaitForNotification();
  });
  ASSERT_OK_AND_ASSIGN(std::unique_ptr<BlockingPool> pool,
                       BlockingPool::Create("pool"));
  EXPECT_FALSE(pool->Withdraw(work));
  pool->Submit(work);
  begun.WaitForNotification();
  EXPECT_FALSE(pool->Withdraw(work));
  go_on.Notify();
}

TEST(BlockingPoolTest, EachThreadHasAUmaskOfItsOwn) {
  constexpr mode_t kOursMask = 02;
  constexpr mode_t kFirstMask = 07;
  constexpr mode_t kSecondMask = 070;
  mode_t ours = syscalls::umask(kOursMask);
  std::atomic<mode_t> found = 0;
  {
    absl::Notification first_set;
    absl::Notification second_set;
    BlockingPool::Work first([&] {
      syscalls::umask(kFirstMask);
      first_set.Notify();
      second_set.WaitForNotification();
      found.store(syscalls::umask(0));
    });
    // On another thread, for the first is in its call.
    BlockingPool::Work second([&] {
      first_set.WaitForNotification();
      syscalls::umask(kSecondMask);
      second_set.Notify();
    });
    ASSERT_OK_AND_ASSIGN(std::unique_ptr<BlockingPool> pool,
                         BlockingPool::Create("pool"));
    pool->Submit(first);
    pool->Submit(second);
  }
  EXPECT_THAT(found.load(), Eq(kFirstMask));
  EXPECT_THAT(syscalls::umask(ours), Eq(kOursMask));
}

// Notified once `kEnough` threads have ended that called SeeItsEnd.
class EndedThreads {
 public:
  static constexpr int kEnough = 16;

  EndedThreads() { EXPECT_THAT(::pthread_key_create(&key_, &CountOne), Eq(0)); }
  EndedThreads(const EndedThreads &) = delete;
  EndedThreads &operator=(const EndedThreads &) = delete;
  EndedThreads(EndedThreads &&) = delete;
  EndedThreads &operator=(EndedThreads &&) = delete;
  // Every such thread has ended.
  ~EndedThreads() { EXPECT_THAT(::pthread_key_delete(key_), Eq(0)); }

  // On a thread, which then counts when it ends.
  void SeeItsEnd() { EXPECT_THAT(::pthread_setspecific(key_, this), Eq(0)); }
  void WaitForEnough() const { enough_.WaitForNotification(); }

 private:
  // What pthread_key_create(3) runs at the end of a thread.
  static void CountOne(void *absl_nonnull self) {
    auto &ended = *static_cast<EndedThreads *>(self);
    if (++ended.count_ == kEnough) ended.enough_.Notify();
  }

  pthread_key_t key_ = 0;
  std::atomic<int> count_ = 0;
  absl::Notification enough_;
};

// Makes `call` `calls` times at once, so that the pool has a thread for each.
void Burst(BlockingPool &pool, int calls, absl::FunctionRef<void()> call) {
  absl::Barrier all_begun(calls);
  absl::BlockingCounter returned(calls);
  std::deque<BlockingPool::Work> works;
  for (int i = 0; i < calls; ++i) {
    pool.Submit(works.emplace_back([&] {
      call();
      // True for one, which would delete a barrier that is on the heap.
      static_cast<void>(all_begun.Block());
      returned.DecrementCount();
    }));
  }
  returned.Wait();
}

// Takes the 10 seconds that a thread sleeps before it ends.
TEST(BlockingPoolTest, AllThreadsButOneEndWhenThereIsNothingToDo) {
  EndedThreads ended;
  absl::Notification ran;
  BlockingPool::Work late([&] { ran.Notify(); });
  // Its one thread sleeps already, so it would end before those of the other.
  ASSERT_OK_AND_ASSIGN(std::unique_ptr<BlockingPool> quiet,
                       BlockingPool::Create("quiet"));
  ASSERT_OK_AND_ASSIGN(std::unique_ptr<BlockingPool> pool,
                       BlockingPool::Create("pool"));
  Burst(*pool, EndedThreads::kEnough + 1, [&] { ended.SeeItsEnd(); });
  ended.WaitForEnough();
  quiet->Submit(late);
  ran.WaitForNotification();
}

// So that the others sleep for long enough to end. A pool that wakes the one
// that has slept longest uses each in turn.
TEST(BlockingPoolTest, TheThreadThatSleptLeastIsWoken) {
  constexpr int kThreads = 20;
  constexpr int kCalls = 1000;
  // One call at a time can need another thread than the call before, whose
  // thread may not sleep yet.
  constexpr size_t kLatest = 4;
  ASSERT_OK_AND_ASSIGN(std::unique_ptr<BlockingPool> pool,
                       BlockingPool::Create("pool"));
  Burst(*pool, kThreads, [] {});
  std::deque<pid_t> latest;
  int among_latest = 0;
  for (int i = 0; i < kCalls; ++i) {
    std::atomic<pid_t> thread = 0;
    absl::Notification ran;
    BlockingPool::Work work([&] {
      thread.store(syscalls::gettid());
      ran.Notify();
    });
    pool->Submit(work);
    ran.WaitForNotification();
    if (absl::c_linear_search(latest, thread.load())) ++among_latest;
    latest.push_back(thread.load());
    if (latest.size() > kLatest) latest.pop_front();
  }
  EXPECT_THAT(among_latest, Gt(kCalls / 2));
}

TEST(BlockingPoolTest, ThreadsSubmitAndWithdrawAtOnce) {
  constexpr int kThreads = 4;
  constexpr int kWorks = 500;
  std::atomic<int> settled = 0;
  ASSERT_OK_AND_ASSIGN(std::unique_ptr<BlockingPool> pool,
                       BlockingPool::Create("pool"));
  auto submit = [&] {
    std::deque<BlockingPool::Work> works;
    absl::BlockingCounter ran(kWorks);
    for (int i = 0; i < kWorks; ++i) {
      BlockingPool::Work &work = works.emplace_back([&] {
        ++settled;
        ran.DecrementCount();
      });
      pool->Submit(work);
      if (i % 2 == 0 && pool->Withdraw(work)) {
        ++settled;
        ran.DecrementCount();
      }
    }
    ran.Wait();
  };
  {
    std::vector<Thread> threads;
    for (int i = 0; i < kThreads; ++i) {
      ASSERT_OK_AND_ASSIGN(Thread thread,
                           Thread::Start({.name = "submits"}, submit));
      threads.push_back(std::move(thread));
    }
  }
  EXPECT_THAT(settled.load(), Eq(kThreads * kWorks));
}

TEST(BlockingPoolTest, ANameThatNoThreadCanHaveIsAnError) {
  EXPECT_THAT(BlockingPool::Create("a name that is too long"),
              StatusIs(absl::StatusCode::kInvalidArgument));
}

// Only the compiler's analysis calls it.
TEST(MutexNegationTest, IsTheMutexItself) {
  absl::Mutex mutex;
  EXPECT_EQ(&!mutex, &mutex);
}

}  // namespace
}  // namespace bedrock
