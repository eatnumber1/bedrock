// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What claude_credit works out, with no input or output of its own: the Cookie
// header from the text of a cookie file, the organization id, and the reading
// from the parts of the Console's reply. //tools/claude_credit/proof proves
// each.
#ifndef TOOLS_CLAUDE_CREDIT_CREDIT_H_
#define TOOLS_CLAUDE_CREDIT_CREDIT_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace bedrock {

// Why a cookie file gave no reading. An error says one of these alone, with the
// file's path and an HTTP status, so that it can carry no text of the file or
// of the reply.
enum class CreditProblem {
  kUnreadable,
  kModeOpenToOthers,
  kNoCookies,
  kBadCookieByte,
  kHeaderTooLong,
  kNoOrganization,
  kRequestFailed,
  kSessionExpired,
  kHttpStatus,
  kReplyShape,
  kExpiryForm,
  kAmounts,
  kOverflow,
};

std::string_view ProblemText(CreditProblem problem);

// A cookie, as two parts of the line that has it.
struct Cookie {
  std::string_view name;
  std::string_view value;
};

// Whether a cookie of `domain` is sent to the Console: the domain is one of
// console.anthropic.com and platform.claude.com, or a parent of one.
bool IsConsoleDomain(std::string_view domain);

// The cookie of a line of a Netscape cookies.txt (seven fields between tabs),
// if it is one of the Console's.
std::optional<Cookie> ConsoleCookie(std::string_view line);

struct CookieHeader {
  std::optional<CreditProblem> problem = std::nullopt;
  size_t size = 0;  // of the header at the start of `out`
};

// Writes into `out` the value of the Cookie header for the cookie file `file`.
// A file with a tab is a cookies.txt: its Console cookies, in order. One
// without is the header itself: its first line with a '=' that is no comment,
// without a leading "Cookie:". An `out` as long as `file` always has room.
CookieHeader MakeCookieHeader(std::string_view file, std::span<char> out);

// Whether `text` is a UUID in lower case.
bool IsUuid(std::string_view text);

// An organization id: a UUID, so that in a URL's path it is one segment of it.
class OrganizationId {
 public:
  static std::optional<OrganizationId> Parse(std::string_view text) {
    if (!IsUuid(text)) return std::nullopt;
    return OrganizationId(text);
  }

  // Part of the text that was parsed.
  std::string_view text() const { return text_; }

 private:
  explicit OrganizationId(std::string_view text) : text_(text) {}

  std::string_view text_;
};

// The first `lastActiveOrg` cookie of `header` that is an organization id.
std::optional<OrganizationId> LastActiveOrganization(std::string_view header);

// A number that orders as times of the form 2026-12-10T00:00:00Z do, for one
// of that form: its digits, four bits each.
std::optional<uint64_t> TimeKey(std::string_view time);

// A grant of promotional credit: when it expires (TimeKey) and its amounts in
// cents.
struct Tranche {
  uint64_t expires = 0;
  int64_t remaining = 0;
  int64_t granted = 0;
};

struct Reading {
  std::optional<CreditProblem> problem = std::nullopt;
  // The rest is meant only without a problem. Amounts are in cents.
  int64_t left = 0;
  int64_t granted = 0;
  int64_t purchased = 0;
  // How far below zero the purchased balance is, or 0. Unsigned: no int64_t
  // holds that of the least balance.
  uint64_t overdrawn = 0;
  // The index of a tranche that expires first; none of no tranche, when
  // nothing is left or granted.
  std::optional<size_t> first = std::nullopt;
};

// The promotional credit of the tranches that expire first, beside the
// purchased balance. Both no tranche and a negative balance are readings: the
// credit is used up, and a last request may cost more than was left.
Reading MakeReading(std::span<const Tranche> tranches, int64_t purchased);

}  // namespace bedrock

#endif  // TOOLS_CLAUDE_CREDIT_CREDIT_H_
