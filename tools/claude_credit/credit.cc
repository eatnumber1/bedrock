// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/claude_credit/credit.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace bedrock {
namespace {

constexpr std::array<std::string_view, 2> kHosts = {"console.anthropic.com",
                                                    "platform.claude.com"};
// The fields of a line of a cookies.txt (curl.se/docs/http-cookies.html):
// domain, include-subdomains, path, secure, expiry, name and value.
constexpr size_t kFields = 7;
// The name is the sixth of them, counted from 0.
constexpr size_t kNameField = 5;
// The value is the last.
constexpr size_t kValueField = 6;
// The first byte that is no control byte: the space (ASCII).
constexpr unsigned char kFirstPrintable = 0x20;
// The one control byte past it: DEL (ASCII).
constexpr unsigned char kDelete = 0x7f;

// No loop here leaves early for what a byte is: the proofs take minutes, or
// never end, for one that does.

// Where the first `wanted` of `text` is, or its size.
size_t Find(std::string_view text, char wanted) {
  size_t found = text.size();
  for (size_t i = 0; i < text.size(); ++i) {
    if (found == text.size() && text[i] == wanted) found = i;
  }
  return found;
}

// `line` without a carriage return at its end. Not line.back(): crux-llvm
// panics on an index of size - 1 if it does not know the size.
std::string_view WithoutReturn(std::string_view line) {
  size_t size = line.size();
  for (size_t i = 0; i < line.size(); ++i) {
    if (i + 1 == line.size() && line[i] == '\r') size = i;
  }
  return line.substr(0, size);
}

// The first line of `rest`, without its end; `rest` is left with what follows.
std::string_view TakeLine(std::string_view &rest) {
  size_t end = Find(rest, '\n');
  std::string_view line = rest.substr(0, end);
  rest.remove_prefix(end < rest.size() ? end + 1 : end);
  return WithoutReturn(line);
}

// std::string_view's == calls bcmp, which crux-llvm has no code for. A proof is
// cheap when `b` is the one whose length it knows.
bool Same(std::string_view a, std::string_view b) {
  if (a.size() != b.size()) return false;
  bool same = true;
  for (size_t i = 0; i < b.size(); ++i) same = same && a[i] == b[i];
  return same;
}

bool Begins(std::string_view text, std::string_view start) {
  return Same(text.substr(0, start.size()), start);
}

bool Has(std::string_view text, char wanted) {
  return Find(text, wanted) != text.size();
}

// Whether no byte of `text` is a control byte or one of `others`.
bool IsClean(std::string_view text, std::string_view others) {
  bool clean = true;
  for (char c : text) {
    auto byte = static_cast<unsigned char>(c);
    clean =
        clean && byte >= kFirstPrintable && byte != kDelete && !Has(others, c);
  }
  return clean;
}

// `text` without the spaces and carriage returns around it.
std::string_view Trimmed(std::string_view text) {
  size_t begin = text.size();
  size_t end = 0;
  for (size_t i = 0; i < text.size(); ++i) {
    bool blank = text[i] == ' ' || text[i] == '\r';
    if (!blank && begin == text.size()) begin = i;
    if (!blank) end = i + 1;
  }
  if (begin >= end) return text.substr(0, 0);
  return text.substr(begin, end - begin);
}

// The text written into `out`, as far as there is room.
struct Writer {
  std::span<char> out;
  size_t size = 0;
  bool full = false;

  void Add(std::string_view text) {
    for (char c : text) {
      if (size == out.size()) {
        full = true;
        return;
      }
      out[size++] = c;
    }
  }

  CookieHeader Done() const {
    if (full) return {.problem = CreditProblem::kHeaderTooLong};
    if (size == 0) return {.problem = CreditProblem::kNoCookies};
    return {.problem = std::nullopt, .size = size};
  }
};

CookieHeader FromCookiesTxt(std::string_view file, Writer writer) {
  while (!file.empty()) {
    std::optional<Cookie> cookie = ConsoleCookie(TakeLine(file));
    if (!cookie.has_value()) continue;
    // A ';' would end the cookie in the header, and a '=' the name.
    if (!IsClean(cookie->name, ";=") || !IsClean(cookie->value, ";")) {
      return {.problem = CreditProblem::kBadCookieByte};
    }
    if (writer.size != 0) writer.Add("; ");
    writer.Add(cookie->name);
    writer.Add("=");
    writer.Add(cookie->value);
  }
  return writer.Done();
}

CookieHeader FromHeaderLine(std::string_view file, Writer writer) {
  constexpr std::string_view kName = "Cookie:";
  while (!file.empty()) {
    std::string_view text = Trimmed(TakeLine(file));
    if (Begins(text, kName)) {
      text = Trimmed(text.substr(kName.size()));
    }
    if (text.empty() || text.front() == '#' || !Has(text, '=')) continue;
    if (!IsClean(text, "")) return {.problem = CreditProblem::kBadCookieByte};
    writer.Add(text);
    break;
  }
  return writer.Done();
}

bool IsDigit(char c) { return c >= '0' && c <= '9'; }

// The domain that the first field of a line names: without the mark of an
// http-only cookie and any dots at its start.
std::string_view DomainOf(std::string_view field) {
  // How curl marks an http-only cookie, in a line that is no comment.
  constexpr std::string_view kHttpOnly = "#HttpOnly_";
  if (Begins(field, kHttpOnly)) field.remove_prefix(kHttpOnly.size());
  size_t dots = 0;
  for (size_t i = 0; i < field.size(); ++i) {
    if (dots == i && field[i] == '.') dots = i + 1;
  }
  return field.substr(dots);
}

// The index of a tranche that expires first; 0 of none.
size_t FirstToExpire(std::span<const Tranche> tranches) {
  size_t first = 0;
  for (size_t i = 1; i < tranches.size(); ++i) {
    if (tranches[i].expires < tranches[first].expires) {
      first = i;
    }
  }
  return first;
}

}  // namespace

std::string_view ProblemText(CreditProblem problem) {
  switch (problem) {
    case CreditProblem::kUnreadable:
      return "cannot be read as a regular file";
    case CreditProblem::kModeOpenToOthers:
      return "is open to others; make it 600 (chmod 600)";
    case CreditProblem::kNoCookies:
      return "holds no cookies of the Console";
    case CreditProblem::kBadCookieByte:
      return "has a cookie with a byte that a header cannot carry";
    case CreditProblem::kHeaderTooLong:
      return "has more cookies than fit";
    case CreditProblem::kNoOrganization:
      return "holds no lastActiveOrg cookie that is an organization id";
    case CreditProblem::kRequestFailed:
      return "the request failed";
    case CreditProblem::kSessionExpired:
      return "SESSION EXPIRED: install the cookies of a new session";
    case CreditProblem::kHttpStatus:
      return "the Console refused the request";
    case CreditProblem::kReplyShape:
      return "the reply is not of the expected shape";
    case CreditProblem::kExpiryForm:
      return "the reply has no expiry time of the form 2026-12-10T00:00:00Z";
    case CreditProblem::kAmounts:
      return "the reply's amounts do not add up";
    case CreditProblem::kOverflow:
      return "the reply's amounts are too large";
  }
  return "failed";
}

bool IsConsoleDomain(std::string_view domain) {
  bool found = false;
  for (std::string_view host : kHosts) {
    // The host and each parent of it: what follows a dot of its.
    for (size_t start = 0; start < host.size(); ++start) {
      if (start > 0 && host[start - 1] != '.') continue;
      bool same = Same(domain, host.substr(start));
      found = found || same;
    }
  }
  return found;
}

std::optional<Cookie> ConsoleCookie(std::string_view line) {
  // One pass, which keeps where the first field ends and where the last two
  // begin: a proof of fields in an array takes far longer.
  size_t tabs = 0;
  size_t domain_end = 0;
  size_t name_start = 0;
  size_t value_start = 0;
  for (size_t i = 0; i < line.size(); ++i) {
    if (line[i] != '\t') continue;
    if (tabs == 0) domain_end = i;
    if (tabs + 1 == kNameField) name_start = i + 1;
    if (tabs + 1 == kValueField) value_start = i + 1;
    ++tabs;
  }
  if (tabs + 1 != kFields) return std::nullopt;
  if (!IsConsoleDomain(DomainOf(line.substr(0, domain_end)))) {
    return std::nullopt;
  }
  return Cookie{.name = line.substr(name_start, value_start - 1 - name_start),
                .value = line.substr(value_start)};
}

CookieHeader MakeCookieHeader(std::string_view file, std::span<char> out) {
  Writer writer{.out = out};
  if (Has(file, '\t')) return FromCookiesTxt(file, writer);
  return FromHeaderLine(file, writer);
}

bool IsUuid(std::string_view text) {
  constexpr std::string_view kForm = "00000000-0000-0000-0000-000000000000";
  if (text.size() != kForm.size()) return false;
  // No early return: proofs are cheaper for it.
  bool has = true;
  for (size_t i = 0; i < kForm.size(); ++i) {
    bool hex = IsDigit(text[i]) || (text[i] >= 'a' && text[i] <= 'f');
    has = has && (kForm[i] == '-' ? text[i] == '-' : hex);
  }
  return has;
}

std::optional<OrganizationId> LastActiveOrganization(std::string_view header) {
  constexpr std::string_view kName = "lastActiveOrg=";
  while (!header.empty()) {
    size_t end = Find(header, ';');
    std::string_view pair = Trimmed(header.substr(0, end));
    header.remove_prefix(end < header.size() ? end + 1 : end);
    if (!Begins(pair, kName)) continue;
    pair.remove_prefix(kName.size());
    std::optional<OrganizationId> id = OrganizationId::Parse(pair);
    if (id.has_value()) return id;
  }
  return std::nullopt;
}

std::optional<uint64_t> TimeKey(std::string_view time) {
  // A '0' of the form stands for any digit, every other byte for itself.
  constexpr std::string_view kForm = "0000-00-00T00:00:00Z";
  if (time.size() != kForm.size()) return std::nullopt;
  // The bits of a decimal digit: 9 is 1001.
  constexpr int kBitsOfADigit = 4;
  bool has = true;
  uint64_t key = 0;
  for (size_t i = 0; i < kForm.size(); ++i) {
    if (kForm[i] == '0') {
      has = has && IsDigit(time[i]);
      key = (key << kBitsOfADigit) | static_cast<uint64_t>(time[i] - '0');
    } else {
      has = has && time[i] == kForm[i];
    }
  }
  if (!has) return std::nullopt;
  return key;
}

Reading MakeReading(std::span<const Tranche> tranches, int64_t purchased) {
  Reading reading{.purchased = purchased};
  if (purchased < 0) reading.overdrawn = 0 - static_cast<uint64_t>(purchased);
  if (tranches.empty()) return reading;
  size_t first = FirstToExpire(tranches);
  reading.first = first;
  for (const Tranche &tranche : tranches) {
    if (tranche.expires != tranches[first].expires) continue;
    if (tranche.remaining < 0 || tranche.granted < 0) {
      return {.problem = CreditProblem::kAmounts};
    }
    if (__builtin_add_overflow(reading.left, tranche.remaining,
                               &reading.left) ||
        __builtin_add_overflow(reading.granted, tranche.granted,
                               &reading.granted)) {
      return {.problem = CreditProblem::kOverflow};
    }
  }
  if (reading.granted == 0 || reading.left > reading.granted) {
    return {.problem = CreditProblem::kAmounts};
  }
  return reading;
}

}  // namespace bedrock
