// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What attack_test.cc says is no longer proven is false: it is run here.
// No proof, and none tried: that it is false of the program as it is built is
// seen where it runs.
#include <cstdint>

#include "gtest/gtest.h"

extern "C" {
bool false_via_memset(int idx);
bool false_via_table(int idx);
bool false_via_branches(int idx);
bool bad_memmove(void);
// False only if it goes on for one number alone, so it is not run here.
void StopUnless(uintptr_t a, uintptr_t n);
void StopUnless(uintptr_t /*a*/, uintptr_t /*n*/) {}
}

namespace bedrock {
namespace {

TEST(AttackRuntimeTest, WhatWasProvenIsFalse) {
  EXPECT_FALSE(false_via_memset(0));
  EXPECT_FALSE(false_via_table(0));
  EXPECT_FALSE(false_via_branches(0));
  EXPECT_FALSE(bad_memmove());
}

}  // namespace
}  // namespace bedrock
