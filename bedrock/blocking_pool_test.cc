// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Runs the pool with real threads.
//
// No proof, and none tried: crux runs one thread, and has no kernel that
// chooses a CPU. The model in bedrock/state_machine/pool_machine.h has every order of the
// steps, but not the code, and bedrock/list_proof/intrusive_list_test.cc proves
// the list alone.
#include "bedrock/blocking_pool.h"

#include <bits/pthreadtypes.h>
#include <pthread.h>
#include <sched.h>
#include <sys/types.h>

#include <atomic>
#include <bit>
#include <cstddef>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/nullability.h"
#include "absl/cleanup/cleanup.h"
#include "absl/functional/function_ref.h"
#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/synchronization/barrier.h"
#include "absl/synchronization/blocking_counter.h"
#include "absl/synchronization/mutex.h"
#include "absl/synchronization/notification.h"
#include "bedrock/cpu_set.h"
#include "bedrock/syscalls.h"
#include "bedrock/syscalls_process.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/thread.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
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

// Has a call made near this thread, and gives the thread that made it.
pid_t ThreadOfANearCall(BlockingPool &pool) {
  std::atomic<pid_t> thread = 0;
  absl::Notification ran;
  BlockingPool::Work work([&] {
    thread.store(syscalls::gettid());
    ran.Notify();
  });
  pool.SubmitNear(work);
  ran.WaitForNotification();
  return thread.load();
}

// Takes the 10 seconds that a thread sleeps before it ends.
TEST(BlockingPoolTest, AllThreadsButOneEndWhenThereIsNothingToDo) {
  constexpr int kQuiet = 8;
  constexpr int kNearCalls = 100;
  EndedThreads ended;
  absl::Notification go_on;
  absl::BlockingCounter ran(kQuiet);
  std::deque<BlockingPool::Work> works;
  // Their threads sleep before those of the other pool, so they would end
  // first. Two sleep in each. The one on this CPU, which the calls ran on, was
  // not the first to sleep, and yet it must stay when the other goes into a
  // call. If it does not sleep yet, it takes that call itself: hence several.
  std::vector<absl_nonnull std::unique_ptr<BlockingPool>> quiet;
  for (int i = 0; i < kQuiet; ++i) {
    ASSERT_OK_AND_ASSIGN(quiet.emplace_back(), BlockingPool::Create("quiet"));
    for (int j = 0; j < kNearCalls; ++j) ThreadOfANearCall(*quiet.back());
    quiet.back()->Submit(
        works.emplace_back([&] { go_on.WaitForNotification(); }));
  }
  ASSERT_OK_AND_ASSIGN(std::unique_ptr<BlockingPool> pool,
                       BlockingPool::Create("pool"));
  Burst(*pool, EndedThreads::kEnough + 1, [&] { ended.SeeItsEnd(); });
  ended.WaitForEnough();
  for (const std::unique_ptr<BlockingPool> &each : quiet) {
    each->Submit(works.emplace_back([&] { ran.DecrementCount(); }));
  }
  ran.Wait();
  go_on.Notify();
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

// Runs `body` on a thread that stays on one CPU, and waits for it.
void OnOneCpu(absl::FunctionRef<void()> body) {
  absl::StatusOr<Thread> thread = Thread::Start(
      {.name = "caller", .affinity = CpuSetOf(syscalls::sched_getcpu())}, body);
  EXPECT_THAT(thread, IsOk());
}

// Whether calls from this thread, which stays on one CPU, come to be made by a
// thread that sleeps bound to it. Not each is: a call that finds that thread
// not asleep yet goes to another, and the two may take turns.
bool CallsBecomeNear(BlockingPool &pool) {
  constexpr int kEnough = 1000;
  constexpr int kMostCalls = 100 * kEnough;
  auto ours = std::bit_cast<CpuSetWords>(CpuSetOf(syscalls::sched_getcpu()));
  auto is_near = [&](pid_t thread) {
    absl::StatusOr<cpu_set_t> found = syscalls::sched_getaffinity(thread);
    return found.ok() && std::bit_cast<CpuSetWords>(*found) == ours;
  };
  int near_calls = 0;
  pid_t before = ThreadOfANearCall(pool);
  pid_t last = before;
  for (int i = 0; i < kMostCalls && near_calls < kEnough; ++i) {
    pid_t near = is_near(before) ? before : last;
    bool sleeps_near = is_near(near);
    before = std::exchange(last, ThreadOfANearCall(pool));
    if (sleeps_near && last == near) ++near_calls;
  }
  return near_calls == kEnough;
}

TEST(BlockingPoolTest, NearCallsWakeAThreadOnTheCpuOfTheirCaller) {
  ASSERT_OK_AND_ASSIGN(std::unique_ptr<BlockingPool> pool,
                       BlockingPool::Create("pool"));
  OnOneCpu([&] { EXPECT_TRUE(CallsBecomeNear(*pool)); });
}

// The call takes the thread that slept on this CPU.
TEST(BlockingPoolTest, NearCallsStayNearWhileOneOfThemTakesForEver) {
  absl::Notification go_on;
  BlockingPool::Work endless([&] { go_on.WaitForNotification(); });
  ASSERT_OK_AND_ASSIGN(std::unique_ptr<BlockingPool> pool,
                       BlockingPool::Create("pool"));
  OnOneCpu([&] {
    EXPECT_TRUE(CallsBecomeNear(*pool));
    pool->SubmitNear(endless);
    EXPECT_TRUE(CallsBecomeNear(*pool));
  });
  go_on.Notify();
}

// Also what the call holds, which ends after it, and the calls on threads that
// such a call's thread has started.
TEST(BlockingPoolTest, ANearCallMayRunWhereverItsProgramMay) {
  constexpr int kRounds = 100;
  constexpr int kThreads = 4;
  ASSERT_OK_AND_ASSIGN(cpu_set_t ours, syscalls::sched_getaffinity(0));
  std::atomic<int> bound = 0;
  auto look = [&] {
    absl::StatusOr<cpu_set_t> found = syscalls::sched_getaffinity(0);
    if (!found.ok() || std::bit_cast<CpuSetWords>(*found) !=
                           std::bit_cast<CpuSetWords>(ours)) {
      ++bound;
    }
  };
  ASSERT_OK_AND_ASSIGN(std::unique_ptr<BlockingPool> pool,
                       BlockingPool::Create("pool"));
  for (int round = 0; round < kRounds; ++round) {
    absl::Barrier all_begun(kThreads);
    absl::BlockingCounter ended(kThreads);
    std::deque<BlockingPool::Work> works;
    for (int i = 0; i < kThreads; ++i) {
      absl::Cleanup end = [&] {
        look();
        ended.DecrementCount();
      };
      pool->SubmitNear(works.emplace_back([&, held = std::move(end)] {
        look();
        // True for one, which would delete a barrier that is on the heap.
        static_cast<void>(all_begun.Block());
      }));
    }
    ended.Wait();
  }
  EXPECT_THAT(bound.load(), Eq(0));
}

TEST(BlockingPoolTest, ThreadsSubmitAndWithdrawAtOnce) {
  constexpr int kThreads = 4;
  constexpr int kWorks = 500;
  constexpr int kNearEach = 3;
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
      if (i % kNearEach == 0) {
        pool->SubmitNear(work);
      } else {
        pool->Submit(work);
      }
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
