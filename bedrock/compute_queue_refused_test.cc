// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// A queue whose pool gets no more threads from the system.
//
// No proof, and none tried: crux runs one thread. formal/compute_queue.tla has
// no calls but those of the queue, so it cannot say what the others wait for.
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <deque>
#include <memory>

#include "absl/base/nullability.h"
#include "absl/synchronization/notification.h"
#include "bedrock/blocking_pool.h"
#include "bedrock/compute_line.h"
#include "bedrock/compute_queue.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/wrapper_calls.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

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

// Not for all the tasks that wait, which may be hours of them.
TEST(ComputeQueueRefusedTest, OthersGetTheOneThreadBetweenTwoTasks) {
  constexpr size_t kTogether = 4;
  constexpr size_t kInBackground = 2;
  constexpr int kMany = 100;
  absl::Notification all_wait;
  std::atomic<size_t> ran = 0;
  std::atomic<size_t> ran_before_awaited = 0;
  std::atomic<size_t> ran_before_call = 0;
  ASSERT_OK_AND_ASSIGN(std::unique_ptr<BlockingPool> pool,
                       BlockingPool::Create("pool"));
  g_no_threads = true;
  {
    std::deque<ComputeQueue::Task> background;
    ComputeQueue::Task awaited(Urgency::kAwaited, 1,
                               [&] { ran_before_awaited.store(ran.load()); });
    BlockingPool::Work call([&] { ran_before_call.store(ran.load()); });
    ComputeQueue queue(*pool,
                       {ComputeLimit{.tasks = kTogether, .bytes = kMany},
                        ComputeLimit{.tasks = kTogether, .bytes = kMany},
                        ComputeLimit{.tasks = kInBackground, .bytes = kMany}});
    for (int i = 0; i < kMany; ++i) {
      queue.Submit(background.emplace_back(Urgency::kBackground, 1, [&] {
        all_wait.WaitForNotification();
        ++ran;
      }));
    }
    queue.Submit(awaited);
    pool->Submit(call);
    all_wait.Notify();
  }
  // The pool has made its calls once it is gone.
  pool.reset();
  EXPECT_THAT(ran_before_awaited.load(), Le(kInBackground));
  EXPECT_THAT(ran_before_call.load(), Le(kInBackground));
}

}  // namespace
}  // namespace bedrock
