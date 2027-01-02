// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// formal/handoff_queue.tla proves the order of the queue's steps, for both
// threads. No proof of the code, and none tried: crux-llvm runs one thread, and
// has no eventfd(2).
#include "bedrock/handoff_queue.h"

#include <sys/resource.h>

#include <cstddef>
#include <functional>
#include <memory>
#include <thread>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::StatusIs;

TEST(HandoffQueueTest, CountsWhatItHasNoRoomFor) {
  // chosen: more than the two that a queue of any kind would hold.
  constexpr size_t kRoom = 5;
  ASSERT_OK_AND_ASSIGN(std::unique_ptr<HandoffQueue<size_t>> queue,
                       HandoffQueue<size_t>::Create(kRoom));
  for (size_t i = 0; i < kRoom; ++i) {
    size_t *item = queue->Free();
    ASSERT_NE(item, nullptr);
    *item = i;
    ASSERT_THAT(queue->Push(), IsOk());
  }
  EXPECT_EQ(queue->Free(), nullptr);
  EXPECT_EQ(queue->Free(), nullptr);
  EXPECT_EQ(queue->TakeLost(), 2U);
  EXPECT_EQ(queue->TakeLost(), 0U);
  ASSERT_NE(queue->Oldest(), nullptr);
  EXPECT_EQ(*queue->Oldest(), 0U);
  queue->Pop();
  EXPECT_NE(queue->Free(), nullptr);
}

// What the other thread found: how many items, and how many it was told are
// lost. The items have to come in order.
struct Found {
  size_t taken = 0;
  size_t lost = 0;
};

// Takes items until the queue is closed.
void TakeAll(HandoffQueue<size_t> &queue, Found &found) {
  bool is_last = false;
  size_t next = 0;
  while (!is_last) {
    ASSERT_THAT(queue.Wait(), IsOk());
    is_last = queue.IsClosed();
    for (const size_t *item = queue.Oldest(); item != nullptr;
         item = queue.Oldest()) {
      EXPECT_GE(*item, next);
      next = *item + 1;
      ++found.taken;
      queue.Pop();
    }
    found.lost += queue.TakeLost();
  }
}

// Two real threads, for the thread sanitizer. There is room for a few only, so
// that each place is used again and again.
TEST(HandoffQueueTest, HandsItemsToTheOtherThreadInOrder) {
  constexpr size_t kItems = 20'000;
  constexpr size_t kRoom = 3;
  ASSERT_OK_AND_ASSIGN(std::unique_ptr<HandoffQueue<size_t>> queue,
                       HandoffQueue<size_t>::Create(kRoom));
  Found found;
  std::thread taker(TakeAll, std::ref(*queue), std::ref(found));
  for (size_t i = 0; i < kItems; ++i) {
    size_t *item = queue->Free();
    if (item == nullptr) continue;
    *item = i;
    EXPECT_THAT(queue->Push(), IsOk());
  }
  EXPECT_THAT(queue->Close(), IsOk());
  taker.join();
  EXPECT_EQ(found.taken + found.lost, kItems);
}

// The limit refuses a new descriptor and leaves the open ones alone.
TEST(HandoffQueueTest, SaysThatNoDescriptorIsLeft) {
  ASSERT_OK_AND_ASSIGN(struct rlimit before,
                       syscalls::getrlimit(RLIMIT_NOFILE));
  ASSERT_THAT(syscalls::setrlimit(RLIMIT_NOFILE,
                                  {.rlim_cur = 0, .rlim_max = before.rlim_max}),
              IsOk());
  absl::Status status = HandoffQueue<size_t>::Create(1).status();
  EXPECT_THAT(syscalls::setrlimit(RLIMIT_NOFILE, before), IsOk());
  EXPECT_THAT(status, StatusIs(absl::StatusCode::kResourceExhausted));
}

}  // namespace
}  // namespace bedrock
