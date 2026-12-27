// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/blocking.h"

#include <type_traits>

#if __has_feature(realtime_sanitizer)
#include <sys/resource.h>
#include <unistd.h>

#include <cstdint>
#endif

#include "gtest/gtest.h"

namespace bedrock {
namespace {

// A reason of no characters is refused where it is written.
static_assert(std::is_convertible_v<decltype("why"), BlockingReason>);
static_assert(!std::is_convertible_v<decltype(""), BlockingReason>);

TEST(BlockOnPurposeTest, GivesWhatTheCallGives) {
  int value = 1;
  EXPECT_EQ(BlockOnPurpose("a test", [&] { return value + 1; }), 2);
  static_assert(std::is_same_v<decltype(BlockOnPurpose(
                                   "a test", [&]() -> int & { return value; })),
                               int &>);
}

#if __has_feature(realtime_sanitizer)
constexpr useconds_t kLongEnoughToWait = 1000;

// RealtimeSanitizer ends the process at a call that blocks here.
void Sleep() [[clang::nonblocking]] {
  BlockOnPurpose("a test", [] { return usleep(kLongEnoughToWait); });
}

TEST(BlockOnPurposeTest, IsNoFindingOfRealtimeSanitizerAndCountsItsWaits) {
  Sleep();
  EXPECT_GE(WaitsOnPurpose(), 1);
}

// A wait counted twice would hide one that is not on purpose.
TEST(BlockOnPurposeTest, CountsAWaitOnceWhenOneIsInAnother) {
  struct rusage usage = {};
  ASSERT_EQ(getrusage(RUSAGE_THREAD, &usage), 0);
  int64_t waited = usage.ru_nvcsw;
  int64_t on_purpose = WaitsOnPurpose();
  BlockOnPurpose("a test", [] {
    Sleep();
    Sleep();
  });
  ASSERT_EQ(getrusage(RUSAGE_THREAD, &usage), 0);
  EXPECT_LE(WaitsOnPurpose() - on_purpose, usage.ru_nvcsw - waited);
}
#else
TEST(BlockOnPurposeTest, CountsNothingWithoutRealtimeSanitizer) {
  BlockOnPurpose("a test", [] {});
  EXPECT_EQ(WaitsOnPurpose(), 0);
}
#endif

}  // namespace
}  // namespace bedrock
