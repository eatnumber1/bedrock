// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// A program that fails wherever a suite or a case of it runs, for
// checks_nothing_test.cc.
// No proof, and none tried: its cases are what gtest is seen to skip.
#include "gtest/gtest.h"

namespace {

class ChecksNothingProbe : public ::testing::Test {
 protected:
  static void SetUpTestSuite() { ADD_FAILURE() << "the suite ran"; }
};

TEST_F(ChecksNothingProbe, IsOfTheSuite) {}

TEST(ChecksNothingProbeAlone, Fails) { ADD_FAILURE() << "the case ran"; }

}  // namespace
