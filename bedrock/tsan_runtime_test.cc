// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// That a test of the ThreadSanitizer build fails on a data race. Only built
// with --config=tsan (BUILD.bazel).
#include <functional>
#include <thread>

#include "gtest/gtest.h"

namespace bedrock {
namespace {

void Set(int &value) { value = 1; }

void Race() {
  int raced = 0;
  std::thread other(Set, std::ref(raced));
  Set(raced);
  other.join();
}

TEST(TsanRuntimeTest, ADataRaceEndsTheTest) {
  // gtest's EXPECT_DEATH expands to an unbraced if.
  // NOLINTNEXTLINE(readability-inconsistent-ifelse-braces)
  EXPECT_DEATH(Race(), "ThreadSanitizer: data race");
}

}  // namespace
}  // namespace bedrock
