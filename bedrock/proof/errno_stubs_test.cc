// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What a proof over errno_stubs may ask of a status is true of the real one,
// which gtest runs this over.
#include <cerrno>
#include <cstdint>

#include "absl/status/status.h"
#include "bedrock/proof/proved_test.h"
#include "bedrock/status.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

// include/linux/err.h:MAX_ERRNO (Linux v6.18).
constexpr uint32_t kMaxErrno = 4095;

void ExpectCarries(const absl::Status &status, int error) {
  EXPECT_EQ(status.ok(), error == 0);
  EXPECT_EQ(StatusToErrno(status), error);
  EXPECT_EQ(CarriedErrno(status), error);
  EXPECT_TRUE(GetErrnoFromStatus(status).ok());
  EXPECT_EQ(status.code(), absl::ErrnoToStatusCode(error));
}

bool OfOwnProcess(int error) {
  return error == EMFILE || error == ENFILE || error == ENOMEM ||
         error == EBADF || error == EFAULT;
}

void ExpectAsTheRealOnes(int error) {
  absl::Status forwarded = ErrnoToStatus(error, "a call");
  ExpectCarries(forwarded, error);
  EXPECT_EQ(ProducedByDcfs(forwarded), OfOwnProcess(error));
  absl::Status produced = ProducedErrnoToStatus(error, "a refusal");
  ExpectCarries(produced, error);
  EXPECT_EQ(ProducedByDcfs(produced), error != 0);
  absl::Status marked = MarkProducedByDcfs(forwarded);
  ExpectCarries(marked, error);
  EXPECT_EQ(ProducedByDcfs(marked), error != 0);
}

PROVED_TEST(ErrnoStubsTest, AStatusCarriesItsErrno) {
  auto error = static_cast<int>(Any32UpTo("error", kMaxErrno));
  ExpectAsTheRealOnes(error);
  SOMETIMES(error == 0);
  SOMETIMES(error != 0);
}

// The grid of the PROVED_TEST has few of them.
TEST(ErrnoStubsTest, EveryErrnoIsCarried) {
  for (uint32_t error = 0; error <= kMaxErrno; ++error) {
    SCOPED_TRACE(error);
    ExpectAsTheRealOnes(static_cast<int>(error));
  }
}

PROVED_TEST(ErrnoStubsTest, AnotherErrorCarriesNone) {
  constexpr auto kLast =
      static_cast<uint32_t>(absl::StatusCode::kUnauthenticated);
  auto code = static_cast<absl::StatusCode>(Any32UpTo("code", kLast));
  absl::Status status(code, "no call");
  EXPECT_EQ(status.code(), code);
  EXPECT_EQ(GetErrnoFromStatus(status).ok(), status.ok());
  EXPECT_EQ(CarriedErrno(status), 0);
  EXPECT_EQ(ProducedByDcfs(status), !status.ok());
  EXPECT_EQ(ProducedByDcfs(MarkProducedByDcfs(status)), !status.ok());
  if (code == absl::StatusCode::kNotFound) {
    EXPECT_EQ(StatusToErrno(status), ENOENT);
  }
  SOMETIMES(status.ok());
  SOMETIMES(!status.ok());
}

}  // namespace
}  // namespace bedrock
