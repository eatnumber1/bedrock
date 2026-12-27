// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/thread.h"

#include <sched.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cerrno>
#include <cstdint>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/cleanup/cleanup.h"
#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "bedrock/proc_file.h"
#include "bedrock/status.h"
#include "bedrock/syscalls_process.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;
using ::testing::ElementsAre;
using ::testing::Eq;
using ::testing::Ne;

// What a body did. Not atomic: the wait for the thread is what makes it safe to
// read.
class Mark {
 public:
  void Set() { set_ = true; }
  bool set() const { return set_; }

 private:
  bool set_ = false;
};

TEST(ThreadTest, TheDestructorWaitsForTheBody) {
  Mark ran;
  {
    ASSERT_OK_AND_ASSIGN(Thread thread,
                         Thread::Start({.name = "body"}, [&] { ran.Set(); }));
  }
  EXPECT_TRUE(ran.set());
}

TEST(ThreadTest, TheDestructorWaitsForWhatTheBodyHolds) {
  Mark destroyed;
  {
    absl::Cleanup destroy = [&] { destroyed.Set(); };
    ASSERT_OK_AND_ASSIGN(
        Thread thread,
        Thread::Start({.name = "holds"}, [held = std::move(destroy)] {}));
  }
  EXPECT_TRUE(destroyed.set());
}

TEST(ThreadTest, AMovedThreadIsWaitedForOnce) {
  Mark ran;
  {
    ASSERT_OK_AND_ASSIGN(Thread first,
                         Thread::Start({.name = "moved"}, [&] { ran.Set(); }));
    Thread second = std::move(first);
  }
  EXPECT_TRUE(ran.set());
}

TEST(ThreadTest, HasItsName) {
  std::vector<absl::StatusOr<std::string>> names;
  {
    ASSERT_OK_AND_ASSIGN(
        Thread thread, Thread::Start({.name = "fifteen bytes.."}, [&] {
          names.push_back(ReadProcFile("/proc/thread-self/comm"));
        }));
  }
  EXPECT_THAT(names, ElementsAre(IsOkAndHolds("fifteen bytes..\n")));
}

TEST(ThreadTest, RefusesALongerName) {
  Mark ran;
  EXPECT_THAT(
      Thread::Start({.name = "sixteen bytes..."}, [&] { ran.Set(); }).status(),
      StatusIs(absl::StatusCode::kInvalidArgument));
  EXPECT_FALSE(ran.set());
}

// A cpu_set_t as the array of words that sched_setaffinity(2) documents: the
// CPU_ macros index it in a way that -Wunsafe-buffer-usage refuses.
using CpuWords = std::array<uint64_t, sizeof(cpu_set_t) / sizeof(uint64_t)>;

TEST(ThreadTest, RunsOnTheCpusItIsGiven) {
  ASSERT_OK_AND_ASSIGN(cpu_set_t ours, syscalls::sched_getaffinity(0));
  CpuWords one = std::bit_cast<CpuWords>(ours);
  auto *first = absl::c_find_if(one, [](uint64_t word) { return word != 0; });
  ASSERT_THAT(first, Ne(one.end()));
  // Its lowest CPU alone.
  *first &= ~*first + 1;
  std::fill(std::next(first), one.end(), 0);

  std::vector<absl::StatusOr<cpu_set_t>> found;
  {
    ASSERT_OK_AND_ASSIGN(
        Thread thread,
        Thread::Start(
            {.name = "pinned", .affinity = std::bit_cast<cpu_set_t>(one)},
            [&] { found.push_back(syscalls::sched_getaffinity(0)); }));
  }
  ASSERT_THAT(found, ElementsAre(IsOk()));
  EXPECT_THAT(std::bit_cast<CpuWords>(*found.front()), Eq(one));
}

TEST(ThreadTest, AThreadThatCannotStartIsAStatus) {
  Mark ran;
  EXPECT_THAT(
      StatusToErrno(Thread::Start({.name = "nowhere", .affinity = cpu_set_t{}},
                                  [&] { ran.Set(); })
                        .status()),
      Eq(EINVAL));
  EXPECT_FALSE(ran.set());
}

}  // namespace
}  // namespace bedrock
