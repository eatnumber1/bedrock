// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The half of a shared_memory_guest_test (shared_memory_guest.bzl) that runs on
// the host. The guests have run, and the list is all there is to compare. No
// proof tried: it is valgrind that sees what a program does.
#include <vector>

#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/shared_names.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

TEST(SharedMemoryGuestTest, IsWhatTheListSays) {
  ASSERT_OK_AND_ASSIGN(std::vector<NamedRecord> records, ReadNamedRecords());
  ExpectSharedList(records);
}

}  // namespace
}  // namespace bedrock
