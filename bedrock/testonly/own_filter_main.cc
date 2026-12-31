// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The main qemu_cc_test puts in gtest_main's place. The pinned
// @googletest//:gtest_main compiles googlemock/src/gmock_main.cc, which
// prints this line and calls InitGoogleMock (that also initializes gtest
// and reads --gmock_* flags). This library is not alwayslink, so a test
// with a main of its own keeps that main.
#include "absl/base/nullability.h"
#include "absl/strings/str_format.h"
#include "bedrock/testonly/own_filter.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  absl::PrintF("Running main() from gmock_main.cc\n");
  ::testing::InitGoogleMock(&argc, argv);
  int failed = bedrock::ApplyBothFilters();
  if (failed != 0) return failed;
  return RUN_ALL_TESTS();
}
