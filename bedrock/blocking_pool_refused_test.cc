// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// A pool that the system refuses threads. Not a proof, because crux runs one
// thread; formal/blocking_pool.tla has the refusals in every order.
#include <sys/types.h>

#include <atomic>
#include <cerrno>
#include <memory>

#include "absl/base/nullability.h"
#include "absl/cleanup/cleanup.h"
#include "absl/log/log_entry.h"
#include "absl/log/log_sink.h"
#include "absl/log/log_sink_registry.h"
#include "absl/status/status.h"
#include "absl/strings/match.h"
#include "absl/synchronization/notification.h"
#include "bedrock/blocking_pool.h"
#include "bedrock/status.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/wrapper_calls.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::testing::Eq;

// Whether a thread cannot be started, and whether one that is started gets no
// umask of its own.
std::atomic<bool> g_no_threads = false;
std::atomic<bool> g_no_umasks = false;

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

// bedrock::syscalls::unshare, which the linker sends here.
// NOLINTNEXTLINE(misc-use-internal-linkage): the linker has to see it.
absl::Status FakeUnshare(int flags) __asm__(
    "__wrap__ZN7bedrock8syscalls7unshareEi");
absl::Status FakeUnshare(int) {
  if (g_no_umasks) {
    [[gnu::section("dcfs_wrappers"), gnu::used]] static constinit WrapperCalls
        calls asm("__dcfs_wrapper_calls__ZN7bedrock8syscalls7unshareEi"){
            WrapperScope::kSuite, ""};
    calls.Fired();
    return ErrnoToStatus(ENOMEM, "unshare");
  }
  return absl::OkStatus();
}

namespace {

// Turns `refusal` on. Off again once the test is over.
[[nodiscard]] auto Refuse(std::atomic<bool> &refusal) {
  refusal = true;
  return absl::MakeCleanup([&refusal] { refusal.store(false); });
}

TEST(BlockingPoolRefusedTest, ThereIsNoPoolWithoutAThread) {
  auto refuse = Refuse(g_no_threads);
  EXPECT_THAT(StatusToErrno(BlockingPool::Create("pool").status()), Eq(EAGAIN));
}

TEST(BlockingPoolRefusedTest, ThereIsNoPoolWhoseThreadSharesItsUmask) {
  auto refuse = Refuse(g_no_umasks);
  EXPECT_THAT(StatusToErrno(BlockingPool::Create("pool").status()), Eq(ENOMEM));
}

void CallsWaitForTheThreadThatThereIs(std::atomic<bool> &refusal) {
  absl::Notification begun;
  absl::Notification go_on;
  absl::Notification withdrawn_ran;
  absl::Notification third_ran;
  ASSERT_OK_AND_ASSIGN(std::unique_ptr<BlockingPool> pool,
                       BlockingPool::Create("pool"));
  auto refuse = Refuse(refusal);
  BlockingPool::Work first([&] {
    begun.Notify();
    go_on.WaitForNotification();
  });
  BlockingPool::Work withdrawn([&] { withdrawn_ran.Notify(); });
  BlockingPool::Work third([&] { third_ran.Notify(); });
  pool->Submit(first);
  begun.WaitForNotification();
  // The only thread is in the first call.
  pool->Submit(withdrawn);
  pool->Submit(third);
  EXPECT_TRUE(pool->Withdraw(withdrawn));
  EXPECT_FALSE(pool->Withdraw(withdrawn));
  EXPECT_FALSE(third_ran.HasBeenNotified());
  go_on.Notify();
  third_ran.WaitForNotification();
  EXPECT_FALSE(withdrawn_ran.HasBeenNotified());
}

TEST(BlockingPoolRefusedTest, WithoutMoreThreadsCallsWaitForTheOneThereIs) {
  CallsWaitForTheThreadThatThereIs(g_no_threads);
}

TEST(BlockingPoolRefusedTest, WithoutMoreUmasksCallsWaitForTheOneThereIs) {
  CallsWaitForTheThreadThatThereIs(g_no_umasks);
}

// The thread that a call runs on.
pid_t ThreadOfACall(BlockingPool &pool) {
  std::atomic<pid_t> thread = 0;
  absl::Notification ran;
  BlockingPool::Work work([&] {
    thread.store(syscalls::gettid());
    ran.Notify();
  });
  pool.Submit(work);
  ran.WaitForNotification();
  return thread.load();
}

// Counts the pool's refusals, and uses the pool while each is written: a log
// may block, and whoever submits must not wait for it.
class RefusalLog : public absl::LogSink {
 public:
  void Watch(BlockingPool &pool) { pool_ = &pool; }
  int count() const { return count_; }

  void Send(const absl::LogEntry &entry) override {
    if (!absl::StrContains(entry.text_message(), "no more threads")) return;
    ++count_;
    BlockingPool::Work never_submitted([] {});
    EXPECT_FALSE(pool_.load()->Withdraw(never_submitted));
  }

 private:
  std::atomic<BlockingPool *> pool_ = nullptr;
  std::atomic<int> count_ = 0;
};

void OnlyTheFirstOfSeveralRefusalsIsLogged(std::atomic<bool> &refusal) {
  constexpr int kCalls = 3;
  RefusalLog log;
  absl::AddLogSink(&log);
  absl::Cleanup remove = [&log] { absl::RemoveLogSink(&log); };
  // The pool ends while it still gets no threads, so that one which is on its
  // way is refused too.
  {
    ASSERT_OK_AND_ASSIGN(std::unique_ptr<BlockingPool> pool,
                         BlockingPool::Create("pool"));
    log.Watch(*pool);
    auto refuse = Refuse(refusal);
    for (int i = 0; i < kCalls; ++i) ThreadOfACall(*pool);
    pool.reset();
  }
  EXPECT_THAT(log.count(), Eq(1));
}

TEST(BlockingPoolRefusedTest, OneLineSaysThatThereAreNoMoreThreads) {
  OnlyTheFirstOfSeveralRefusalsIsLogged(g_no_threads);
}

TEST(BlockingPoolRefusedTest, OneLineSaysThatThereAreNoMoreUmasks) {
  OnlyTheFirstOfSeveralRefusalsIsLogged(g_no_umasks);
}

void ThePoolGrowsAfter(std::atomic<bool> &refusal) {
  ASSERT_OK_AND_ASSIGN(std::unique_ptr<BlockingPool> pool,
                       BlockingPool::Create("pool"));
  pid_t only = 0;
  {
    auto refuse = Refuse(refusal);
    only = ThreadOfACall(*pool);
    EXPECT_THAT(ThreadOfACall(*pool), Eq(only));
  }
  // Each call has the pool try again. The old thread is in no call for ever, so
  // in the end a call finds only the new one asleep.
  while (ThreadOfACall(*pool) == only) continue;
}

TEST(BlockingPoolRefusedTest, ThePoolGrowsOnceItGetsThreads) {
  ThePoolGrowsAfter(g_no_threads);
}

TEST(BlockingPoolRefusedTest, ThePoolGrowsOnceItGetsUmasks) {
  ThePoolGrowsAfter(g_no_umasks);
}

}  // namespace
}  // namespace bedrock
