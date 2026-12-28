// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// A trap in a sanitizer build is reported with its stack: libc++'s bounds
// checks trap in a project that builds with _LIBCPP_HARDENING_MODE. The guest
// asks for the report (handle_sigill in guest/init_main.cc). Only built under
// --config=asan, --config=ubsan and --config=msan (BUILD.bazel).
#include "gtest/gtest.h"

namespace {

TEST(SanitizerTrapTest, ATrapIsReportedByTheSanitizer) {
  // gtest's EXPECT_DEATH expands to an unbraced if.
  // NOLINTNEXTLINE(readability-inconsistent-ifelse-braces)
  EXPECT_DEATH(__builtin_trap(), "Sanitizer: ILL");
}

}  // namespace
