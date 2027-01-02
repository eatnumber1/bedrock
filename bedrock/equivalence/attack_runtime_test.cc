// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What attack_test.cc says is no longer proven is false: it is run here.
// No proof, and none tried: that it is false of the program as it is built is
// seen where it runs.
#include "gtest/gtest.h"

extern "C" {
bool false_via_memset(int idx);
bool false_via_table(int idx);
bool bad_memmove(void);
}

namespace bedrock {
namespace {

TEST(AttackRuntimeTest, WhatWasProvenIsFalse) {
  EXPECT_FALSE(false_via_memset(0));
  EXPECT_FALSE(false_via_table(0));
  EXPECT_FALSE(bad_memmove());
}

}  // namespace
}  // namespace bedrock
