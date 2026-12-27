// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What a proof over errno_stubs may ask of a status is true of the real one,
// which gtest runs this over.
#include <cstdint>

#include "absl/status/status.h"
#include "bedrock/proof/proved_test.h"
#include "bedrock/status.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

// EPERM to ELOOP: every number has a name.
constexpr uint32_t kMost = 40;

PROVED_TEST(ErrnoStubsTest, AStatusCarriesItsErrno) {
  auto error = static_cast<int>(Any32UpTo("error", kMost));
  absl::Status status = ErrnoToStatus(error, "a call");
  EXPECT_EQ(status.ok(), error == 0);
  EXPECT_EQ(StatusToErrno(status), error);
  EXPECT_EQ(CarriedErrno(status), error);
  EXPECT_EQ(CarriedErrno(absl::CancelledError()), 0);
  SOMETIMES(status.ok());
  SOMETIMES(!status.ok());
}

}  // namespace
}  // namespace bedrock
