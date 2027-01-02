// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// No proof: the texts are fixed forms, and the rest is what the kernel does
// with a socket. Tried: crux-llvm, which has no stand-in for absl::StrCat and
// runs no system call.
#include "bedrock/journal.h"

#include <fcntl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/types.h>

#include <array>
#include <cstddef>
#include <span>
#include <string>
#include <string_view>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/strings/str_cat.h"
#include "bedrock/fd.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/process.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::StatusIs;
using ::testing::Not;

TEST(JournalFieldTest, HasItsSizeIfItHasLines) {
  std::string entry;
  AddJournalField(entry, "PRIORITY", "6");
  AddJournalField(entry, "MESSAGE", "a=b");
  EXPECT_EQ(entry, "PRIORITY=6\nMESSAGE=a=b\n");
  entry.clear();
  AddJournalField(entry, "MESSAGE", "a\nb");
  constexpr std::array<char, 8> kSize = {3};
  EXPECT_EQ(entry, absl::StrCat("MESSAGE\n",
                                std::string_view(kSize.data(), kSize.size()),
                                "a\nb\n"));
}

TEST(JournalStreamTest, IsTheOneWithTheseNumbers) {
  constexpr dev_t kDevice = 9;
  constexpr ino_t kInode = 1234;
  struct stat output = {};
  output.st_dev = kDevice;
  output.st_ino = kInode;
  EXPECT_TRUE(IsJournalStream("9:1234", output));
  for (std::string_view other :
       {"", "9", "9:", "8:1234", "9:1235", "9:1234x"}) {
    EXPECT_FALSE(IsJournalStream(other, output)) << other;
  }
}

class JournalTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ASSERT_OK_AND_ASSIGN(directory_, syscalls::open(::testing::TempDir(),
                                                    O_RDONLY | O_DIRECTORY));
    // A socket's path has to be short, and the directory's need not be.
    path_ = absl::StrCat(
        ProcFdPath(directory_), "/",
        ::testing::UnitTest::GetInstance()->current_test_info()->name());
  }

  FileDescriptor directory_;
  std::string path_;
};

TEST_F(JournalTest, GetsWhatIsSent) {
  ASSERT_OK_AND_ASSIGN(FileDescriptor socket, BoundUnixDatagramSocket(path_));
  ASSERT_OK_AND_ASSIGN(Journal journal, Journal::Connect(path_));
  ASSERT_THAT(journal.Send("MESSAGE=x\n"), IsOk());
  constexpr size_t kRoom = 64;
  std::array<char, kRoom> bytes = {};
  ASSERT_OK_AND_ASSIGN(
      syscalls::ReceivedMessage message,
      syscalls::recvmsg(socket, std::as_writable_bytes(std::span(bytes)), 0));
  EXPECT_EQ(std::string_view(bytes.data(), message.size), "MESSAGE=x\n");
}

// The last one: a path that is copied though it is too long ends the program.
TEST_F(JournalTest, SaysThatNothingListens) {
  constexpr size_t kTooLong = 200;
  EXPECT_THAT(Journal::Connect(path_), Not(IsOk()));
  EXPECT_THAT(Journal::Connect(std::string(kTooLong, 'x')),
              StatusIs(absl::StatusCode::kInvalidArgument));
}

// The limit refuses a new descriptor and leaves the open ones alone.
TEST(JournalConnectTest, SaysThatNoDescriptorIsLeft) {
  ASSERT_OK_AND_ASSIGN(struct rlimit before,
                       syscalls::getrlimit(RLIMIT_NOFILE));
  ASSERT_THAT(syscalls::setrlimit(RLIMIT_NOFILE,
                                  {.rlim_cur = 0, .rlim_max = before.rlim_max}),
              IsOk());
  absl::Status status = Journal::Connect("/socket").status();
  EXPECT_THAT(syscalls::setrlimit(RLIMIT_NOFILE, before), IsOk());
  EXPECT_THAT(status, StatusIs(absl::StatusCode::kResourceExhausted));
}

}  // namespace
}  // namespace bedrock
