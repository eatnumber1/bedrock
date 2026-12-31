// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// RunCurl with a fake curl (testonly/fake_curl.cc). That the quoted value of
// a text reads back as the text is proved (//tools/claude_credit/proof).
//
// No proof of this: it starts a process; tried: crux-llvm runs no kernel call,
// and a proof over stand-ins for them would not show what curl is given.
#include "bedrock/curl.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/strings/str_cat.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/test_argument.h"
#include "bedrock/whole_file.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::StatusIs;
using ::testing::AllOf;
using ::testing::HasSubstr;
using ::testing::Not;
using ::testing::Optional;

// rwx for the owner alone.
constexpr auto kOwnerDirectory = 0700;

// A directory for one test, with the fake curl's replies.
std::string Directory(std::string_view name, std::string_view reply) {
  std::string directory = absl::StrCat(testing::TempDir(), "/", name);
  EXPECT_THAT(syscalls::mkdir(directory, kOwnerDirectory), IsOk());
  EXPECT_THAT(
      WriteStringToFile(absl::StrCat(directory, "/curl.reply.1"), reply),
      IsOk());
  return directory;
}

TEST(RunCurlTest, GivesTheReplyAndCurlTheEnvironmentLessItsTlsSecrets) {
  std::string directory =
      Directory("reply", "22\ntwo\nlines\n404 text/plain; charset=utf-8");
  std::vector<std::pair<std::string, std::string>> environment = {
      {"TEST_TMPDIR", directory},
      {"SSLKEYLOGFILE", "/nowhere/keys"},
      {"HOME", "/nowhere"}};

  ASSERT_OK_AND_ASSIGN(CurlReply reply, RunCurl(TestArgumentPath("fake_curl"),
                                                "silent\n", environment));

  EXPECT_THAT(reply.exit_status, Optional(22));
  EXPECT_EQ(reply.http_status, 404);
  EXPECT_EQ(reply.content_type, "text/plain; charset=utf-8");
  EXPECT_EQ(reply.body, "two\nlines");
  ASSERT_OK_AND_ASSIGN(std::string record, ReadFileToString(absl::StrCat(
                                               directory, "/curl.record")));
  EXPECT_THAT(
      record,
      AllOf(HasSubstr("HOME=/nowhere\n"), Not(HasSubstr("SSLKEYLOGFILE")),
            HasSubstr("STDIN\nsilent\n"
                      "write-out = \"\\n%{http_code} %{content_type}\"\n")));
}

TEST(RunCurlTest, ACurlThatASignalEndedHasNoExitStatusAndNoReply) {
  std::string directory = Directory("killed", "KILL\n");
  std::vector<std::pair<std::string, std::string>> environment = {
      {"TEST_TMPDIR", directory}};

  ASSERT_OK_AND_ASSIGN(CurlReply reply, RunCurl(TestArgumentPath("fake_curl"),
                                                "silent\n", environment));

  EXPECT_EQ(reply.exit_status, std::nullopt);
  EXPECT_EQ(reply.http_status, 0);
}

TEST(RunCurlTest, ALastLineWithoutAStatusGivesNone) {
  std::string directory = Directory("no-status", "0\nbody\nnonsense");
  std::vector<std::pair<std::string, std::string>> environment = {
      {"TEST_TMPDIR", directory}};

  ASSERT_OK_AND_ASSIGN(CurlReply reply, RunCurl(TestArgumentPath("fake_curl"),
                                                "silent\n", environment));

  EXPECT_EQ(reply.http_status, 0);
  EXPECT_EQ(reply.content_type, "");
  // The same of one with a space and no number before it.
  ASSERT_THAT(WriteStringToFile(absl::StrCat(directory, "/curl.reply.2"),
                                "0\nbody\nnot a status"),
              IsOk());
  ASSERT_OK_AND_ASSIGN(
      reply, RunCurl(TestArgumentPath("fake_curl"), "silent\n", environment));
  EXPECT_EQ(reply.http_status, 0);
  EXPECT_EQ(reply.content_type, "");
}

TEST(CurlQuotedTest, RefusesANulWithoutShowingTheText) {
  EXPECT_THAT(
      CurlQuoted(std::string_view("secret\0", 7)),
      StatusIs(absl::StatusCode::kInvalidArgument, Not(HasSubstr("secret"))));
}

}  // namespace
}  // namespace bedrock
