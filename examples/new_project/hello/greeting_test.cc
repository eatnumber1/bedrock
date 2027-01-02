// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "hello/greeting.h"

#include "gtest/gtest.h"

namespace hello {
namespace {

// No proof, and none tried: absl::StrCat gives an empty string in one, as the
// README.md of bedrock says ("Proofs").
TEST(GreetingTest, NamesWhomItGreets) {
  EXPECT_EQ(Greeting("world"), "hello, world");
}

}  // namespace
}  // namespace hello
