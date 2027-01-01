// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/caller_locks_ref.h"

#include <concepts>
#include <string>

#include "gtest/gtest.h"

namespace bedrock {
namespace {

static_assert(std::convertible_to<int (*)(int), CallerLocksRef<int(int)>>);
static_assert(!std::convertible_to<int (*)(int), CallerLocksRef<int()>>);

// No proof, and none tried: it hands on a call to absl::FunctionRef.
TEST(CallerLocksRefTest, CallsWhatItWasGivenWithTheArguments) {
  auto note = [](std::string &text, int count) {
    text += " and changed";
    return count + 1;
  };
  CallerLocksRef<int(std::string &, int)> call = note;
  CallerLocksRef<int(std::string &, int)> copy = call;
  std::string text = "given";
  EXPECT_EQ(copy(text, 1), 2);
  EXPECT_EQ(text, "given and changed");
}

}  // namespace
}  // namespace bedrock
