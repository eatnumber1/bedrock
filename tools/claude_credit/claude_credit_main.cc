// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// claude_credit FILE...
//
// Prints a line for each cookie file of a session of the Claude Console: the
// promotional credit that is left of what was granted, when it expires (UTC)
// and the purchased balance, or that no promotional credit is left, and by how
// much a balance below zero is overdrawn. A file has either the value of a request's Cookie
// header or a Netscape cookies.txt, and no bits for others (mode 600). Several
// files are read one after another, and one that fails does not stop the
// others. Exit status 0: all were read. 2: a session among them has expired.
// 1: any other failure.
//
// Needs curl in PATH. Sends the Console's cookies to platform.claude.com alone,
// over https, on curl's standard input. Prints no cookie, organization id or
// account.

#include <fcntl.h>
#include <sys/stat.h>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "absl/base/nullability.h"
#include "absl/container/fixed_array.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/types/span.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/curl.h"
#include "bedrock/fd.h"
#include "bedrock/span_of.h"
#include "bedrock/subprocess.h"
#include "bedrock/syscalls.h"
#include "bedrock/syscalls_environment.h"
#include "tools/claude_credit/credit.h"
#include "tools/claude_credit/reply.h"
#include "weakens/process_runner.h"

namespace {

using bedrock::CreditProblem;

// The exit statuses (above).
constexpr int kAllRead = 0;
constexpr int kFailed = 1;
constexpr int kExpired = 2;

// HTTP status codes and the starts of their classes (RFC 9110, 15).
// 200 OK (RFC 9110, 15.3.1).
constexpr int kOk = 200;
// The first redirection (RFC 9110, 15.4).
constexpr int kRedirects = 300;
// The first client error (RFC 9110, 15.5).
constexpr int kClientErrors = 400;
// 401 Unauthorized (RFC 9110, 15.5.2).
constexpr int kUnauthorized = 401;
// 403 Forbidden (RFC 9110, 15.5.4).
constexpr int kForbidden = 403;

constexpr std::string_view kUsage = "usage: claude_credit FILE...\n";
constexpr std::string_view kUrlStart =
    "https://platform.claude.com/api/organizations/";
constexpr std::string_view kUrlEnd = "/prepaid/credits";

// Why a file gave no reading.
struct Failure {
  CreditProblem problem;
  int http_status = 0;  // 0: none to show
  // Of a call that failed: its code alone, which can carry no text.
  absl::StatusCode cause = absl::StatusCode::kOk;
};

// The text of the file at `path`, if it is a regular file that only its owner
// can use. The mode is that of the file that was opened, not of the path.
std::optional<Failure> ReadCookieFile(const std::string &path,
                                      std::string &text) {
  // Not to wait for the other end of a named pipe.
  absl::StatusOr<bedrock::FileDescriptor> fd =
      bedrock::syscalls::open(path, O_RDONLY | O_NONBLOCK);
  if (!fd.ok()) {
    return Failure{.problem = CreditProblem::kUnreadable,
                   .cause = fd.status().code()};
  }
  absl::StatusOr<struct stat> info = bedrock::BackingFstat(*fd);
  if (!info.ok() || !S_ISREG(info->st_mode)) {
    return Failure{.problem = CreditProblem::kUnreadable};
  }
  if ((info->st_mode & (S_IRWXG | S_IRWXO)) != 0) {
    return Failure{.problem = CreditProblem::kModeOpenToOthers};
  }
  absl::StatusOr<std::string> contents = bedrock::ReadAll(*fd);
  if (!contents.ok()) {
    return Failure{.problem = CreditProblem::kUnreadable,
                   .cause = contents.status().code()};
  }
  text = *std::move(contents);
  return std::nullopt;
}

// Curl's configuration for the request of the organization's credit.
absl::StatusOr<std::string> RequestConfig(bedrock::OrganizationId organization,
                                          std::string_view cookies) {
  ASSIGN_OR_RETURN(std::string url,
                   bedrock::CurlQuoted(
                       absl::StrCat(kUrlStart, organization.text(), kUrlEnd)));
  ASSIGN_OR_RETURN(std::string cookie,
                   bedrock::CurlQuoted(absl::StrCat("Cookie: ", cookies)));
  // No `location`: a redirect is not followed. max-time, seconds: a request
  // that hangs says so by no event (docs/rules/style/no-timers.md); 15 s as in
  // the tool that this one replaces, one timeout per call and no retry (russ,
  // 2026-11-05).
  return absl::StrCat("silent\n", "proto = \"=https\"\n", "max-time = 15\n",
                      "url = ", url, "\n", "header = ", cookie, "\n",
                      "header = \"Accept: application/json\"\n",
                      "header = \"User-Agent: bedrock-claude-credit/1\"\n");
}

// Whether `reply` says that the session is over: refused, sent elsewhere (to
// the login page) or answered with a page.
bool IsExpired(const bedrock::CurlReply &reply) {
  int status = reply.http_status;
  if (status == kUnauthorized || status == kForbidden) return true;
  if (status >= kRedirects && status < kClientErrors) return true;
  return status == kOk && !absl::StrContains(reply.content_type, "json");
}

// The reading of the session in the cookie file at `path`.
std::optional<Failure> Read(const std::string &path, std::string_view curl,
                            bedrock::ReplyReading &result) {
  std::string file;
  if (std::optional<Failure> failure = ReadCookieFile(path, file)) {
    return failure;
  }
  absl::FixedArray<char> room(file.size());
  bedrock::CookieHeader header =
      bedrock::MakeCookieHeader(file, absl::MakeSpan(room));
  if (header.problem.has_value()) return Failure{.problem = *header.problem};
  std::string_view cookies(room.data(), header.size);
  std::optional<bedrock::OrganizationId> organization =
      bedrock::LastActiveOrganization(cookies);
  if (!organization.has_value()) {
    return Failure{.problem = CreditProblem::kNoOrganization};
  }
  absl::StatusOr<std::string> config = RequestConfig(*organization, cookies);
  if (!config.ok()) {
    return Failure{.problem = CreditProblem::kRequestFailed,
                   .cause = config.status().code()};
  }
  absl::StatusOr<bedrock::CurlReply> reply =
      // No variable of ours reaches curl, so that none of them (a proxy, a
      // file for the TLS secrets) says where the cookies go.
      bedrock::RunCurl(curl, *config, {});
  if (!reply.ok() || reply->exit_status != 0) {
    return Failure{.problem = CreditProblem::kRequestFailed};
  }
  if (IsExpired(*reply)) {
    return Failure{.problem = CreditProblem::kSessionExpired,
                   .http_status = reply->http_status};
  }
  if (reply->http_status != kOk) {
    return Failure{.problem = CreditProblem::kHttpStatus,
                   .http_status = reply->http_status};
  }
  result = bedrock::ReadReply(reply->body);
  if (result.reading.problem.has_value()) {
    return Failure{.problem = *result.reading.problem};
  }
  return std::nullopt;
}

std::string Dollars(uint64_t cents) {
  // Cents in a dollar, by its name.
  constexpr uint64_t kCentsInADollar = 100;
  return absl::StrFormat("$%d.%02d", cents / kCentsInADollar,
                         cents % kCentsInADollar);
}

// Prints the line of the file that was given as `name`; returns its status.
int Report(std::string_view name, const std::string &path,
           std::string_view curl) {
  bedrock::ReplyReading result;
  std::optional<Failure> failure = Read(path, curl, result);
  if (failure.has_value()) {
    absl::FPrintF(
        stderr, "claude_credit: %s: %s%s%s\n", name,
        bedrock::ProblemText(failure->problem),
        failure->cause == absl::StatusCode::kOk
            ? ""
            : absl::StrCat(" (", absl::StatusCodeToString(failure->cause), ")"),
        failure->http_status == 0
            ? ""
            : absl::StrFormat(" (HTTP %d)", failure->http_status));
    return failure->problem == CreditProblem::kSessionExpired ? kExpired
                                                              : kFailed;
  }
  const bedrock::Reading &reading = result.reading;
  // MakeReading gives no amount below zero but the balance, whose size is
  // `overdrawn`.
  std::string promotional = "no promotional credit left";
  if (reading.first.has_value()) {
    promotional = absl::StrFormat(
        "%s left of %s promotional, expires %s", Dollars(static_cast<uint64_t>(reading.left)),
        Dollars(static_cast<uint64_t>(reading.granted)), result.expires_at);
  }
  std::string balance =
      reading.overdrawn == 0
          ? absl::StrCat("purchased ", Dollars(static_cast<uint64_t>(reading.purchased)))
          : absl::StrCat("overdrawn by ", Dollars(reading.overdrawn));
  absl::PrintF("%s: %s; %s\n", name, promotional, balance);
  return kAllRead;
}

}  // namespace

// The standard library throws only on allocation failure, which this tool does
// not handle (no catch: style 1.2).
// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc can escape.
int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  // The one place argv gets a length (bedrock/span_of.h).
  std::span<char *absl_nonnull> arguments =
      bedrock::SpanOf(argv, static_cast<size_t>(argc));
  if (arguments.size() < 2) {
    absl::FPrintF(stderr, "%s", kUsage);
    return kFailed;
  }
  absl::StatusOr<std::string> curl = groundrules::ResolveProgram(
      "curl", bedrock::syscalls::getenv("PATH").value_or(""));
  if (!curl.ok()) {
    absl::FPrintF(stderr, "claude_credit: no curl in PATH (%s)\n",
                  absl::StatusCodeToString(curl.status().code()));
    return kFailed;
  }
  // `bazel run` starts a program in its runfiles, and says here where it was
  // started itself: a relative FILE is one of that directory.
  std::optional<std::string> directory =
      bedrock::syscalls::getenv("BUILD_WORKING_DIRECTORY");
  int status = kAllRead;
  for (std::string_view name : arguments.subspan(1)) {
    std::string path(name);
    if (directory.has_value() && !name.starts_with('/')) {
      path = absl::StrCat(*directory, "/", name);
    }
    int one = Report(name, path, *curl);
    // An expired session above any other failure.
    if (one == kExpired || status == kAllRead) status = one;
  }
  return status;
}
