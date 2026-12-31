// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "gtest/gtest.h"

namespace bedrock {
namespace {

class ChecksNothing : public ::testing::Environment {
 public:
  void SetUp() override {
    GTEST_SKIP() << "checks nothing under ThreadSanitizer";
  }
};

// Installed when the binary starts, before RUN_ALL_TESTS: the library is
// alwayslink, and only a global's constructor runs before a main of the
// program's own.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wglobal-constructors"
[[maybe_unused]] const ::testing::Environment *environment =
    ::testing::AddGlobalTestEnvironment(new ChecksNothing);
#pragma clang diagnostic pop

}  // namespace
}  // namespace bedrock
