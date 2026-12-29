// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/testonly/fd_census.h"

#include "gtest/gtest.h"

namespace bedrock {
namespace {

// Installed when the binary starts, before RUN_ALL_TESTS: the library is
// alwayslink. The main is gtest_main's, so only a global's constructor runs
// before it.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wglobal-constructors"
[[maybe_unused]] const ::testing::TestEventListener *listener =
    InstallFdCensusListener();
#pragma clang diagnostic pop

}  // namespace
}  // namespace bedrock
