// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// A pool that the system refuses threads, or the CPUs of its callers.
//
// No proof, and none tried: crux runs one thread. bedrock/state_machine/pool_machine.h has
// the refusals of threads in every order.
#include <sched.h>
#include <sys/types.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/cleanup/cleanup.h"
#include "absl/functional/function_ref.h"
#include "absl/log/log_entry.h"
#include "absl/log/log_sink.h"
#include "absl/log/log_sink_registry.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/synchronization/barrier.h"
#include "absl/synchronization/blocking_counter.h"
#include "absl/synchronization/notification.h"
#include "bedrock/blocking_pool.h"
#include "bedrock/cpu_set.h"
#include "bedrock/status.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/case_name.h"
#include "bedrock/testonly/wrapper_calls.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::testing::Eq;
using ::testing::Gt;

// Whether a thread cannot be started, and whether one that is started gets no
// umask of its own.
std::atomic<bool> g_no_threads = false;
std::atomic<bool> g_no_umasks = false;

// What goes wrong when a thread binds itself to a CPU.
enum class Binding {
  kWorks,
  kUnknownCpus,  // sched_getaffinity(2) fails.
  kNotThatCpu,   // The thread may not run there.
  kNotAllowed,   // sched_setaffinity(2) fails.
};
std::atomic<Binding> g_binding = Binding::kWorks;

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

// The same for bedrock::syscalls::sched_getaffinity and sched_setaffinity.
absl::StatusOr<cpu_set_t> RealGetaffinity(pid_t pid) __asm__(
    "__real__ZN7bedrock8syscalls17sched_getaffinityEi");
// NOLINTNEXTLINE(misc-use-internal-linkage): the linker has to see it.
absl::StatusOr<cpu_set_t> FakeGetaffinity(pid_t pid) __asm__(
    "__wrap__ZN7bedrock8syscalls17sched_getaffinityEi");
absl::StatusOr<cpu_set_t> FakeGetaffinity(pid_t pid) {
  Binding binding = g_binding;
  if (binding == Binding::kUnknownCpus || binding == Binding::kNotThatCpu) {
    [[gnu::section("dcfs_wrappers"), gnu::used]] static constinit WrapperCalls
        calls asm(
            "__dcfs_wrapper_calls__ZN7bedrock8syscalls17sched_getaffinityEi"){
            WrapperScope::kSuite, ""};
    calls.Fired();
    if (binding == Binding::kNotThatCpu) return cpu_set_t{};
    return ErrnoToStatus(EINVAL, "sched_getaffinity");
  }
  return RealGetaffinity(pid);
}

absl::Status RealSetaffinity(pid_t pid, const cpu_set_t &mask) __asm__(
    "__real__ZN7bedrock8syscalls17sched_setaffinityEiRK9cpu_set_t");
// NOLINTNEXTLINE(misc-use-internal-linkage): the linker has to see it.
absl::Status FakeSetaffinity(pid_t pid, const cpu_set_t &mask) __asm__(
    "__wrap__ZN7bedrock8syscalls17sched_setaffinityEiRK9cpu_set_t");
absl::Status FakeSetaffinity(pid_t pid, const cpu_set_t &mask) {
  if (g_binding == Binding::kNotAllowed) {
    [[gnu::section("dcfs_wrappers"), gnu::used]] static constinit WrapperCalls
        calls asm(
            "__dcfs_wrapper_calls__ZN7bedrock8syscalls17sched_"
            "setaffinityEiRK9cpu_set_t"){WrapperScope::kSuite, ""};
    calls.Fired();
    return ErrnoToStatus(EINVAL, "sched_setaffinity");
  }
  return RealSetaffinity(pid, mask);
}

namespace {

int CountCpus(const cpu_set_t &set) {
  int count = 0;
  for (uint64_t word : std::bit_cast<CpuSetWords>(set)) {
    count += std::popcount(word);
  }
  return count;
}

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

// The thread that makes a call which `submit` submits.
pid_t ThreadOf(absl::FunctionRef<void(BlockingPool::Work &)> submit) {
  std::atomic<pid_t> thread = 0;
  absl::Notification ran;
  BlockingPool::Work work([&] {
    thread.store(syscalls::gettid());
    ran.Notify();
  });
  submit(work);
  ran.WaitForNotification();
  return thread.load();
}

pid_t ThreadOfACall(BlockingPool &pool) {
  return ThreadOf([&](BlockingPool::Work &work) { pool.Submit(work); });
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

// How many CPUs `thread` may run on, 0 for the calling one.
int CpusOf(pid_t thread) {
  absl::StatusOr<cpu_set_t> found = RealGetaffinity(thread);
  return found.ok() ? CountCpus(*found) : 0;
}

// Returns once a thread sleeps bound to a CPU, or is about to.
void BindAThread(BlockingPool &pool) {
  pid_t thread = 0;
  do {
    thread = ThreadOf([&](BlockingPool::Work &work) { pool.SubmitNear(work); });
  } while (CpusOf(thread) != 1);
}

// Has more calls made near this thread at once than the pool has threads, so
// that each of those makes one, several times. Gives the fewest CPUs that one
// of the calls might run on.
int FewestCpusOfNearCalls(BlockingPool &pool, int calls) {
  constexpr int kRounds = 10;
  std::vector<std::atomic<int>> cpus(static_cast<size_t>(calls));
  int fewest = CPU_SETSIZE;
  for (int round = 0; round < kRounds; ++round) {
    absl::Barrier all_begun(calls);
    absl::BlockingCounter returned(calls);
    std::deque<BlockingPool::Work> works;
    for (std::atomic<int> &found : cpus) {
      pool.SubmitNear(works.emplace_back([&] {
        found.store(CpusOf(0));
        // True for one, which would delete a barrier that is on the heap.
        static_cast<void>(all_begun.Block());
        returned.DecrementCount();
      }));
    }
    returned.Wait();
    for (const std::atomic<int> &found : cpus) {
      fewest = std::min(fewest, found.load());
    }
  }
  return fewest;
}

class BlockingPoolUnboundTest
    : public ::testing::TestWithParam<NamedInput<Binding>> {};

// Whether they never could be bound, or are bound when that begins to fail.
// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(BlockingPoolUnboundTest, CallsRun) {
  constexpr int kCalls = 8;
  absl::Cleanup restore = [] { g_binding = Binding::kWorks; };
  for (bool from_the_start : {true, false}) {
    ASSERT_OK_AND_ASSIGN(std::unique_ptr<BlockingPool> pool,
                         BlockingPool::Create("pool"));
    if (!from_the_start) BindAThread(*pool);
    g_binding = GetParam().input;
    EXPECT_THAT(FewestCpusOfNearCalls(*pool, kCalls), Gt(0));
    g_binding = Binding::kWorks;
    // Each thread frees itself now, also one that a bound thread started. More
    // calls than before, so that each has one.
    EXPECT_THAT(FewestCpusOfNearCalls(*pool, 2 * kCalls), Eq(CpusOf(0)));
  }
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Cases, BlockingPoolUnboundTest,
    ::testing::Values(NamedInput<Binding>{"TheCpusAreUnknown",
                                          Binding::kUnknownCpus},
                      NamedInput<Binding>{"NotThatCpu", Binding::kNotThatCpu},
                      NamedInput<Binding>{"NotAllowed", Binding::kNotAllowed}),
    CaseName());

}  // namespace
}  // namespace bedrock
