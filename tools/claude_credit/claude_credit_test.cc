// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// claude_credit as a program, with a fake curl and invented cookies.
//
// No proof of this: it starts a process, reads files and runs simdjson; tried:
// crux-llvm runs no kernel call and no code without bitcode. Nor of a whole
// cookies.txt (its lines are proved); tried: crux-llvm over files of up to 23,
// 8, 6 and 4 bytes, which ran past 900 s or panicked on a poison value.
#include <sys/types.h>
#include <sys/wait.h>

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_replace.h"
#include "bedrock/subprocess.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/case_name.h"
#include "bedrock/testonly/test_argument.h"
#include "bedrock/whole_file.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::testing::AllOf;
using ::testing::EndsWith;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::Not;

// rwx for the owner alone.
constexpr mode_t kOwnerDirectory = 0700;
// rw for the owner alone, as a cookie file must be.
constexpr mode_t kOwnerFile = 0600;
// The same, and r for the group.
constexpr mode_t kGroupReadable = 0640;

// Made up: nobody's session and nobody's organization.
constexpr std::string_view kSecret = "SECRETSESSION123";
constexpr std::string_view kOrganization =
    "00000000-0000-4000-8000-0000000000aa";

std::string CookiesTxt() {
  return absl::StrCat(
      "# Netscape HTTP Cookie File\n", ".claude.com\tTRUE\t/\tTRUE\t0\t",
      "lastActiveOrg\t", kOrganization, "\n",
      "#HttpOnly_.platform.claude.com\tTRUE\t/\tTRUE\t0\tsessionKey\t", kSecret,
      "\n", ".example.org\tTRUE\t/\tTRUE\t0\tforeign\tFOREIGNSECRET\n");
}

// The shape of the Console's reply, every id and amount replaced.
constexpr std::string_view kReply =
    R"({"amount":18734,"amount_without_scoped_credits":1234,"tranches":[],)"
    R"("promo_tranches":[)"
    R"({"remaining_amount_minor_units":900,"granted_amount_minor_units":900,)"
    R"("expires_at":"2027-01-10T00:00:00Z"},)"
    R"({"remaining_amount_minor_units":17505,)"
    R"("granted_amount_minor_units":20000,)"
    R"("expires_at":"2026-12-10T00:00:00Z"}]})";

// What the fake curl does when it is to answer `body` with `status`.
std::string Answer(std::string_view body, std::string_view status = "200",
                   std::string_view type = "application/json") {
  return absl::StrCat("0\n", body, "\n", status, " ", type);
}

struct Ran {
  int status = 0;
  std::string output;  // standard output and error
};

// A directory of the test's own, with a `curl` that is the fake one.
class ClaudeCreditTest : public testing::Test {
 protected:
  void SetUp() override {
    directory_ = absl::StrCat(
        testing::TempDir(), "/",
        absl::StrReplaceAll(
            testing::UnitTest::GetInstance()->current_test_info()->name(),
            {{"/", "."}}));
    ASSERT_THAT(syscalls::mkdir(directory_, kOwnerDirectory), IsOk());
    ASSERT_THAT(syscalls::symlink(TestArgumentPath("fake_curl"),
                                  absl::StrCat(directory_, "/curl")),
                IsOk());
  }

  // The path of a file `name` with `text` and `mode`.
  std::string File(std::string_view name, std::string_view text,
                   mode_t mode = kOwnerFile) {
    std::string path = absl::StrCat(directory_, "/", name);
    EXPECT_THAT(WriteStringToFile(path, text), IsOk());
    EXPECT_THAT(syscalls::chmod(path, mode), IsOk());
    return path;
  }

  // What the n-th request is answered with.
  void Replies(int n, std::string_view reply) {
    File(absl::StrCat("curl.reply.", n), reply);
  }

  std::string Record() {
    absl::StatusOr<std::string> record =
        ReadFileToString(absl::StrCat(directory_, "/curl.record"));
    return record.ok() ? *record : "";
  }

  // Runs the tool in the directory, with PATH and `more` for an environment.
  Ran Tool(const std::vector<std::string> &files,
           const std::vector<std::pair<std::string, std::string>> &more = {}) {
    std::vector<std::string> argv = {"claude_credit"};
    argv.insert(argv.end(), files.begin(), files.end());
    std::vector<std::pair<std::string, std::string>> environment = {
        {"PATH", directory_}};
    environment.insert(environment.end(), more.begin(), more.end());
    absl::StatusOr<ProgramRun> run =
        RunProgram(TestArgumentPath("claude_credit"), argv, Capture::kOutput,
                   {.directory = directory_, .environment = environment});
    EXPECT_THAT(run, IsOk());
    if (!run.ok() || !WIFEXITED(run->wait_status)) {
      return {.status = -1, .output = ""};
    }
    return {.status = WEXITSTATUS(run->wait_status), .output = run->output};
  }

  std::string directory_;
};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_F(ClaudeCreditTest, PrintsALineForEachFileAndGoesOnPastAFailure) {
  std::string first = File("first", CookiesTxt());
  std::string missing = absl::StrCat(directory_, "/missing");
  std::string header = File(
      "header", absl::StrCat("Cookie: a=b; lastActiveOrg=", kOrganization));
  Replies(1, Answer(kReply));
  Replies(2, Answer(kReply));

  Ran run = Tool({first, missing, header});

  EXPECT_EQ(run.status, 1);
  std::string line =
      ": $175.05 left of $200.00 promotional, expires 2026-12-10T00:00:00Z; "
      "purchased $12.34\n";
  EXPECT_THAT(run.output,
              AllOf(HasSubstr(absl::StrCat(first, line)),
                    HasSubstr(absl::StrCat(header, line)),
                    HasSubstr(absl::StrCat(
                        "claude_credit: ", missing,
                        ": cannot be read as a regular file (NOT_FOUND)\n"))));
}

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_F(ClaudeCreditTest, SendsTheCookiesOnCurlsStandardInputAlone) {
  std::string cookies = File("cookies", CookiesTxt());
  Replies(1, Answer(kReply));

  Ran run = Tool({cookies}, {{"SSLKEYLOGFILE", "/nowhere/keys"}});

  EXPECT_EQ(run.status, 0);
  std::string record = Record();
  size_t input = record.find("\nSTDIN\n");
  ASSERT_NE(input, std::string::npos);
  EXPECT_THAT(
      record.substr(0, input),
      // An empty environment, which has no file for TLS secrets.
      AllOf(HasSubstr("ARGV\ncurl\n-q\n--config\n-\n"), EndsWith("\nENV\n"),
            Not(HasSubstr(kSecret)), Not(HasSubstr(kOrganization))));
  EXPECT_THAT(
      record.substr(input),
      AllOf(HasSubstr(absl::StrCat(
                "url = \"https://platform.claude.com/api/organizations/",
                kOrganization, "/prepaid/credits\"\n")),
            HasSubstr(
                absl::StrCat("header = \"Cookie: lastActiveOrg=", kOrganization,
                             "; sessionKey=", kSecret, "\"\n")),
            HasSubstr("proto = \"=https\"\n"), HasSubstr("max-time = 15\n"),
            Not(HasSubstr("location")), Not(HasSubstr("FOREIGN"))));
  EXPECT_THAT(run.output,
              AllOf(Not(HasSubstr(kSecret)), Not(HasSubstr(kOrganization))));
}

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_F(ClaudeCreditTest, AnExpiredSessionExitsTwoBesideAnyOtherFailure) {
  std::string cookies = File("cookies", CookiesTxt());
  std::vector<std::string> replies = {
      Answer("{}", "401"), Answer("", "403"), Answer("", "302", ""),
      Answer("<html></html>", "200", "text/html")};
  int request = 0;
  for (const std::string &reply : replies) Replies(++request, reply);

  Ran run = Tool({"/missing", cookies, cookies, cookies, cookies, "/missing"});

  EXPECT_EQ(run.status, 2);
  for (std::string_view status : {"401", "403", "302", "200"}) {
    EXPECT_THAT(run.output,
                HasSubstr(absl::StrCat(
                    "SESSION EXPIRED: install the cookies of a new session "
                    "(HTTP ",
                    status, ")\n")));
  }
}

// One way for a file to give no reading.
struct Refused {
  std::string_view name;
  std::string cookies;
  std::string reply;  // what curl does; empty if it is not to run
  std::string_view says;
  mode_t mode = kOwnerFile;
};

class RefusedTest : public ClaudeCreditTest,
                    public testing::WithParamInterface<Refused> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(RefusedTest, ExitsOneAndSaysWhyWithoutTheInput) {
  std::string cookies = File("cookies", GetParam().cookies, GetParam().mode);
  if (!GetParam().reply.empty()) Replies(1, GetParam().reply);

  Ran run = Tool({cookies});

  EXPECT_EQ(run.status, 1);
  EXPECT_EQ(run.output, absl::StrCat("claude_credit: ", cookies, ": ",
                                     GetParam().says, "\n"));
  if (GetParam().reply.empty()) {
    EXPECT_THAT(Record(), IsEmpty());
  }
}

constexpr std::string_view kShape = "the reply is not of the expected shape";

// The reply with one tranche of these members.
std::string OneTranche(std::string_view members) {
  return Answer(
      absl::StrCat(R"({"amount_without_scoped_credits":1,"promo_tranches":[{)",
                   members, "}]}"));
}

std::string Amounts(std::string_view remaining, std::string_view granted,
                    std::string_view expires_at = "2026-12-10T00:00:00Z") {
  return OneTranche(absl::StrCat(R"("remaining_amount_minor_units":)",
                                 remaining, R"(,"granted_amount_minor_units":)",
                                 granted, R"(,"expires_at":")", expires_at,
                                 "\""));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Cases, RefusedTest,
    testing::Values(
        Refused{.name = "AFileOthersCanRead",
                .cookies = CookiesTxt(),
                .reply = "",
                .says = "is open to others; make it 600 (chmod 600)",
                .mode = kGroupReadable},
        Refused{.name = "NoCookies",
                .cookies = "# nothing\n",
                .reply = "",
                .says = "holds no cookies of the Console"},
        Refused{.name = "OnlyForeignCookies",
                .cookies = ".example.org\tTRUE\t/\tTRUE\t0\ta\tb=c\n",
                .reply = "",
                .says = "holds no cookies of the Console"},
        Refused{.name = "ACookieWithASemicolon",
                .cookies = ".claude.com\tTRUE\t/\tTRUE\t0\ta\tb;c\n",
                .reply = "",
                .says = "has a cookie with a byte that a header cannot carry"},
        Refused{.name = "ACookieWithAControlByte",
                .cookies = ".claude.com\tTRUE\t/\tTRUE\t0\ta\tb\x01\n",
                .reply = "",
                .says = "has a cookie with a byte that a header cannot carry"},
        Refused{.name = "ACookieNameWithAnEquals",
                .cookies = ".claude.com\tTRUE\t/\tTRUE\t0\ta=b\tc\n",
                .reply = "",
                .says = "has a cookie with a byte that a header cannot carry"},
        Refused{.name = "AHeaderWithAControlByte",
                .cookies = "a=\x01\n",
                .reply = "",
                .says = "has a cookie with a byte that a header cannot carry"},
        Refused{.name = "NoOrganization",
                .cookies = "lastActiveOrg=../../x\n",
                .reply = "",
                .says = "holds no lastActiveOrg cookie that is an "
                        "organization id"},
        Refused{.name = "AServerError",
                .cookies = CookiesTxt(),
                .reply = Answer("{}", "500"),
                .says = "the Console refused the request (HTTP 500)"},
        Refused{.name = "CurlFailing",
                .cookies = CookiesTxt(),
                .reply = "28\n\n000 ",
                .says = "the request failed"},
        Refused{.name = "CurlKilled",
                .cookies = CookiesTxt(),
                .reply = "KILL\n",
                .says = "the request failed"},
        Refused{.name = "NotJson",
                .cookies = CookiesTxt(),
                .reply = Answer("SECRET not json"),
                .says = kShape},
        Refused{.name = "NoPurchasedAmount",
                .cookies = CookiesTxt(),
                .reply = Answer(R"({"promo_tranches":[]})"),
                .says = kShape},
        Refused{.name = "NoTrancheList",
                .cookies = CookiesTxt(),
                .reply = Answer(R"({"amount_without_scoped_credits":1})"),
                .says = kShape},
        Refused{.name = "ATrancheWithoutAnAmount",
                .cookies = CookiesTxt(),
                .reply = OneTranche(R"("expires_at":"x")"),
                .says = kShape},
        Refused{.name = "ATrancheWithoutAnExpiry",
                .cookies = CookiesTxt(),
                .reply = OneTranche(R"("remaining_amount_minor_units":1,)"
                                    R"("granted_amount_minor_units":2)"),
                .says = kShape},
        Refused{.name = "ATrancheWithoutTheGrantedAmount",
                .cookies = CookiesTxt(),
                .reply = OneTranche(R"("remaining_amount_minor_units":1,)"
                                    R"("expires_at":"x")"),
                .says = kShape},
        Refused{.name = "AFractionOfACent",
                .cookies = CookiesTxt(),
                .reply = Amounts("1.5", "2"),
                .says = kShape},
        Refused{.name = "AnExpiryWithAFraction",
                .cookies = CookiesTxt(),
                .reply = Amounts("1", "2", "2026-12-10T00:00:00.5Z"),
                .says = "the reply has no expiry time of the form "
                        "2026-12-10T00:00:00Z"},
        Refused{.name = "ANegativeAmount",
                .cookies = CookiesTxt(),
                .reply = Amounts("-1", "2"),
                .says = "the reply's amounts do not add up"},
        Refused{.name = "MoreLeftThanGranted",
                .cookies = CookiesTxt(),
                .reply = Amounts("3", "2"),
                .says = "the reply's amounts do not add up"},
        Refused{.name = "ASumThatOverflows",
                .cookies = CookiesTxt(),
                .reply = Answer(
                    R"({"amount_without_scoped_credits":1,"promo_tranches":[)"
                    R"({"remaining_amount_minor_units":1,)"
                    R"("granted_amount_minor_units":9223372036854775807,)"
                    R"("expires_at":"2026-12-10T00:00:00Z"},)"
                    R"({"remaining_amount_minor_units":1,)"
                    R"("granted_amount_minor_units":1,)"
                    R"("expires_at":"2026-12-10T00:00:00Z"}]})"),
                .says = "the reply's amounts are too large"}),
    CaseName());

struct Printed {
  std::string_view name;
  std::string_view reply;
  // The line, after the file's name.
  std::string_view says;
};

class PrintedTest : public ClaudeCreditTest,
                    public testing::WithParamInterface<Printed> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(PrintedTest, ExitsZeroAndPrintsTheLine) {
  std::string cookies = File("cookies", CookiesTxt());
  Replies(1, Answer(GetParam().reply));

  Ran run = Tool({cookies});

  EXPECT_EQ(run.status, 0);
  EXPECT_EQ(run.output,
            absl::StrCat(cookies, ": ", GetParam().says, "\n"));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Cases, PrintedTest,
    testing::Values(
        // The members that matter of the reply for an account that has used
        // up its credit.
        Printed{.name = "UsedUpAndOverdrawn",
                .reply = R"({"amount":-46,"amount_without_scoped_credits":-46,)"
                         R"("tranches":[],"promo_tranches":[],)"
                         R"("next_expires_at":null})",
                .says = "no promotional credit left; overdrawn by $0.46"},
        Printed{.name = "UsedUp",
                .reply = R"({"amount_without_scoped_credits":0,)"
                         R"("promo_tranches":[]})",
                .says = "no promotional credit left; purchased $0.00"},
        // The least balance there is, whose amount no int64_t holds.
        Printed{.name = "OverdrawnBesideATranche",
                .reply = R"({"amount_without_scoped_credits":)"
                         R"(-9223372036854775808,"promo_tranches":[)"
                         R"({"remaining_amount_minor_units":1,)"
                         R"("granted_amount_minor_units":2,)"
                         R"("expires_at":"2026-12-10T00:00:00Z"}]})",
                .says = "$0.01 left of $0.02 promotional, expires "
                        "2026-12-10T00:00:00Z; overdrawn by "
                        "$92233720368547758.08"}),
    CaseName());

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_F(ClaudeCreditTest, ARelativeFileIsOfTheDirectoryOfBazelRun) {
  std::string elsewhere = absl::StrCat(directory_, "/elsewhere");
  ASSERT_THAT(syscalls::mkdir(elsewhere, kOwnerDirectory), IsOk());
  File("elsewhere/cookies", CookiesTxt());
  std::string absolute = File("absolute", CookiesTxt());
  Replies(1, Answer(kReply));
  Replies(2, Answer(kReply));

  Ran run =
      Tool({"cookies", absolute}, {{"BUILD_WORKING_DIRECTORY", elsewhere}});

  EXPECT_EQ(run.status, 0);
  EXPECT_THAT(run.output, HasSubstr("cookies: $175.05 left of $200.00"));
}

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_F(ClaudeCreditTest, ADirectoryOrAFileThatCannotBeReadIsNoCookieFile) {
  // /proc/self/mem is a regular file of its owner alone whose read at 0 fails.
  Ran run = Tool({directory_, "/proc/self/mem"});

  EXPECT_EQ(run.status, 1);
  EXPECT_THAT(run.output,
              AllOf(HasSubstr(absl::StrCat(
                        directory_, ": cannot be read as a regular file\n")),
                    HasSubstr("/proc/self/mem: cannot be read as a regular "
                              "file (")));
}

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_F(ClaudeCreditTest, SaysWhatItNeeds) {
  EXPECT_THAT(Tool({}).output, HasSubstr("usage: claude_credit FILE..."));

  Ran run = Tool({"cookies"}, {{"PATH", "/nowhere"}});

  EXPECT_EQ(run.status, 1);
  EXPECT_EQ(run.output, "claude_credit: no curl in PATH (NOT_FOUND)\n");
}

}  // namespace
}  // namespace bedrock
