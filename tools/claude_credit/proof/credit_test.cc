// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// crux-llvm proofs of ../credit.h and //bedrock:curl_quote, up to the bounds
// below. Not proved, tested: a whole cookies.txt, LastActiveOrganization's
// search, and past the bounds a "#HttpOnly_" line and a "Cookie:" file.
// Not covered: longer input; simdjson (../reply.cc); curl, and whether it
// reads a quoted value as Unquoted does (curl(1) -K); the service; the main.
// An error carries no input text by type: CreditProblem.
#include "tools/claude_credit/credit.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

#include "absl/base/nullability.h"
#include "bedrock/curl_quote.h"
#include "bedrock/proof/proved_test.h"
#include "tools/claude_credit/proof/stand_ins.h"

namespace bedrock {
namespace {

// Any text of up to N bytes, each any byte.
template <size_t kSize>
struct AnyText {
  explicit AnyText(const void *absl_nonnull name)
      : size(Any32UpTo(name, kSize)) {
    constexpr uint32_t kByte = 0xff;
    for (char &c : bytes) c = static_cast<char>(Any32UpTo("byte", kByte));
  }
  std::string_view view() const { return {bytes.data(), size}; }

  std::array<char, kSize> bytes = {};
  size_t size;
};

// Without memcmp, which is what string_view's == calls.
bool Same(std::string_view a, std::string_view b) {
  if (a.size() != b.size()) return false;
  bool same = true;
  for (size_t i = 0; i < b.size(); ++i) same = same && a[i] == b[i];
  return same;
}

// The hosts and each parent of them.
bool IsListed(std::string_view domain) {
  return Same(domain, "console.anthropic.com") ||
         Same(domain, "anthropic.com") || Same(domain, "platform.claude.com") ||
         Same(domain, "claude.com") || Same(domain, "com");
}

constexpr size_t kDomainBound = 24;

PROOF(ClaudeCreditProof, ADomainIsAHostOrAParentOfOne) {
  AnyText<kDomainBound> domain("size");
  bool ours = IsConsoleDomain(domain.view());
  EXPECT_EQ(ours, IsListed(domain.view()));
  SOMETIMES(ours);
  SOMETIMES(!ours);
}

// The domain that a line's first field names: after the mark of an http-only
// cookie and any dots.
std::string_view DomainOf(std::string_view field) {
  constexpr std::string_view kMark = "#HttpOnly_";
  if (Same(field.substr(0, kMark.size()), kMark)) {
    field.remove_prefix(kMark.size());
  }
  size_t dots = 0;
  for (size_t i = 0; i < field.size(); ++i) {
    if (dots == i && field[i] == '.') dots = i + 1;
  }
  return field.substr(dots);
}

// The tabs between the seven fields of a line of a cookies.txt.
constexpr size_t kSixTabs = 6;

// The claim of one line.
void CheckLine(std::string_view line) {
  size_t tabs = 0;
  size_t first_tab = line.size();
  for (size_t i = 0; i < line.size(); ++i) {
    if (line[i] == '\t' && tabs == 0) first_tab = i;
    tabs += line[i] == '\t' ? 1 : 0;
  }
  g_domain_asked = DomainAsked();
  std::optional<Cookie> cookie = ConsoleCookie(line);
  // A line of seven fields asks of its domain, and no other line does.
  EXPECT_EQ(g_domain_asked.count, tabs == kSixTabs ? 1U : 0U);
  EXPECT_EQ(cookie.has_value(), tabs == kSixTabs && g_domain_asked.answer);
  SOMETIMES(cookie.has_value());
  SOMETIMES(tabs == kSixTabs && !cookie.has_value());
  if (tabs != kSixTabs) return;
  std::string_view domain = DomainOf(line.substr(0, first_tab));
  EXPECT_TRUE(g_domain_asked.domain.data() == domain.data());
  EXPECT_EQ(g_domain_asked.domain.size(), domain.size());
  if (!cookie.has_value()) return;
  // The value ends the line, the name is before the tab before it, neither has
  // a tab and each is after one: the sixth and seventh fields.
  auto name_at = static_cast<size_t>(cookie->name.data() - line.data());
  auto value_at = static_cast<size_t>(cookie->value.data() - line.data());
  EXPECT_EQ(value_at + cookie->value.size(), line.size());
  EXPECT_EQ(name_at + cookie->name.size() + 1, value_at);
  // Found by a scan, which computes no index that could leave the line.
  size_t tabs_before = 0;
  bool tab_within = false;
  for (size_t i = 0; i < line.size(); ++i) {
    bool before = i + 1 == name_at || i + 1 == value_at;
    if (before && line[i] == '\t') ++tabs_before;
    tab_within = tab_within || (!before && i >= name_at && line[i] == '\t');
  }
  EXPECT_EQ(tabs_before, 2U);
  EXPECT_FALSE(tab_within);
}

constexpr size_t kLineBound = 12;

PROOF(ClaudeCreditProof, ALineGivesACookieOnlyForOurDomains) {
  AnyText<kLineBound> text("size");
  // Each length by itself: crux-llvm takes far longer for a length that it
  // does not know.
  for (size_t size = 0; size <= kLineBound; ++size) {
    CheckLine({text.bytes.data(), size});
  }
}

bool IsControl(char c) {
  // The space, the first byte that is no control byte, and DEL (ASCII).
  constexpr unsigned char kSpace = 0x20;
  // DEL (ASCII).
  constexpr unsigned char kDelete = 0x7f;
  auto byte = static_cast<unsigned char>(c);
  return byte < kSpace || byte == kDelete;
}

constexpr size_t kHeaderFileBound = 4;

// What starts a comment.
constexpr char kComment = '#';

bool IsBlank(char c) { return c == ' ' || c == '\r'; }

// Where the first byte before `start` on its line is that is no blank, or
// `start`. Every index here and below is one that no byte of the file decides:
// crux-llvm panics on some that do.
size_t LeadOf(std::string_view file, size_t start) {
  size_t line_start = 0;
  for (size_t i = 0; i < start; ++i) {
    if (file[i] == '\n') line_start = i + 1;
  }
  size_t lead = start;
  for (size_t i = 0; i < start; ++i) {
    if (i >= line_start && !IsBlank(file[i]) && lead == start) lead = i;
  }
  return lead;
}

// Whether what is before `start` on its line is blanks, or "Cookie:" among
// them.
bool StartsItsLine(std::string_view file, size_t start) {
  constexpr std::string_view kName = "Cookie:";
  size_t lead = LeadOf(file, start);
  bool is = lead == start || start - lead >= kName.size();
  for (size_t i = 0; i < start; ++i) {
    bool named = false;
    for (size_t k = 0; k < kName.size(); ++k) {
      named = named || (i == lead + k && file[i] == kName[k]);
    }
    if (i >= lead) {
      is = is && (i - lead < kName.size() ? named : IsBlank(file[i]));
    }
  }
  return is;
}

// Whether `header` is the bytes of `file` from `start`, with no more around
// them on their line than "Cookie:" and blanks.
bool IsALineFrom(std::string_view file, size_t start,
                 const std::array<char, kHeaderFileBound> &out, size_t size) {
  bool is = size <= file.size() - start && StartsItsLine(file, start);
  bool ended = false;
  for (size_t i = start; i < file.size(); ++i) {
    size_t in = i - start;
    if (in < size) {
      is = is && out[in] == file[i];
    } else {
      ended = ended || file[i] == '\n';
      is = is && (ended || IsBlank(file[i]));
    }
  }
  return is;
}

void CheckHeaderLine(std::string_view file) {
  for (char c : file) {
    if (c == '\t') return;
  }
  std::array<char, kHeaderFileBound> out = {};
  CookieHeader result =
      MakeCookieHeader(file, std::span<char>(out).first(file.size()));
  EXPECT_TRUE(result.problem != CreditProblem::kHeaderTooLong);
  SOMETIMES(result.problem == CreditProblem::kBadCookieByte);
  if (result.problem.has_value()) return;
  bool found = false;
  for (size_t start = 0; start < file.size(); ++start) {
    found = IsALineFrom(file, start, out, result.size) || found;
  }
  EXPECT_TRUE(found);
  bool clean = true;
  for (size_t i = 0; i < out.size(); ++i) {
    clean = clean && (i >= result.size || !IsControl(out[i]));
  }
  EXPECT_TRUE(clean);
  EXPECT_TRUE(result.size > 0 && out[0] != kComment);
  SOMETIMES(result.size < file.size());
}

PROOF(ClaudeCreditProof, AFileWithoutATabGivesOneOfItsLines) {
  AnyText<kHeaderFileBound> text("size");
  for (size_t size = 0; size <= kHeaderFileBound; ++size) {
    CheckHeaderLine({text.bytes.data(), size});
  }
}

constexpr size_t kUuidBound = 40;

// The bytes of a UUID's text, and where its hyphens are (RFC 9562, 4).
constexpr std::string_view kUuidForm = "00000000-0000-0000-0000-000000000000";

PROOF(ClaudeCreditProof, AnIdIsAUuidExactlyInItsForm) {
  AnyText<kUuidBound> text("size");
  std::string_view id = text.view();
  bool form = id.size() == kUuidForm.size();
  if (form) {
    for (size_t i = 0; i < kUuidForm.size(); ++i) {
      char c = id[i];
      bool hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
      form = form && (kUuidForm[i] == '-' ? c == '-' : hex);
    }
  }
  EXPECT_EQ(IsUuid(id), form);
  SOMETIMES(form);
  SOMETIMES(!form && id.size() == kUuidForm.size());
}

constexpr size_t kTimeBound = 21;
constexpr size_t kTimeSize = 20;

bool HasForm(std::string_view time) {
  constexpr std::string_view kForm = "0000-00-00T00:00:00Z";
  if (time.size() != kForm.size()) return false;
  bool has = true;
  for (size_t i = 0; i < kForm.size(); ++i) {
    bool digit = time[i] >= '0' && time[i] <= '9';
    has = has && (kForm[i] == '0' ? digit : time[i] == kForm[i]);
  }
  return has;
}

PROOF(ClaudeCreditProof, ATimeHasAKeyExactlyInItsForm) {
  AnyText<kTimeBound> text("size");
  bool keyed = TimeKey(text.view()).has_value();
  EXPECT_EQ(keyed, HasForm(text.view()));
  SOMETIMES(keyed);
  SOMETIMES(!keyed && text.size == kTimeSize);
}

PROOF(ClaudeCreditProof, KeysOrderAsTheirTimesDo) {
  std::array<char, kTimeSize> a = {};
  std::array<char, kTimeSize> b = {};
  constexpr uint32_t kByte = 0xff;
  for (char &c : a) c = static_cast<char>(Any32UpTo("byte", kByte));
  for (char &c : b) c = static_cast<char>(Any32UpTo("byte", kByte));
  std::optional<uint64_t> first = TimeKey({a.data(), a.size()});
  std::optional<uint64_t> second = TimeKey({b.data(), b.size()});
  if (!first.has_value() || !second.has_value()) return;
  bool decided = false;
  bool before = false;
  for (size_t i = 0; i < kTimeSize; ++i) {
    if (!decided && a[i] != b[i]) {
      decided = true;
      before = a[i] < b[i];
    }
  }
  EXPECT_EQ(*first < *second, before);
  EXPECT_EQ(*first == *second, !decided);
  SOMETIMES(before);
  SOMETIMES(!decided);
}

constexpr size_t kMostTranches = 3;

// The claim of a reading of the first `count` of the tranches `all`.
void CheckReading(std::span<const Tranche> all, size_t count,
                  int64_t purchased) {
  Reading reading = MakeReading(all.first(count), purchased);
  SOMETIMES(!reading.problem.has_value() && count == kMostTranches &&
            reading.granted > all[0].granted);
  SOMETIMES(reading.problem == CreditProblem::kOverflow);
  bool none = count == 0;
  SOMETIMES(!reading.problem.has_value() && none && reading.overdrawn > 0);
  SOMETIMES(!reading.problem.has_value() && !none && reading.overdrawn > 0);
  uint64_t first = all[0].expires;
  for (size_t i = 1; i < count; ++i) {
    first = std::min(first, all[i].expires);
  }
  // Wider than any sum of three, so that nothing here overflows.
  __int128 left = 0;
  __int128 granted = 0;
  bool negative = false;
  for (size_t i = 0; i < count; ++i) {
    if (all[i].expires != first) continue;
    negative = negative || all[i].remaining < 0 || all[i].granted < 0;
    left += all[i].remaining;
    granted += all[i].granted;
  }
  // No tranche has nothing to add up.
  bool adds_up = none || (!negative && left <= INT64_MAX &&
                          granted <= INT64_MAX && granted > 0 &&
                          left <= granted);
  EXPECT_EQ(!reading.problem.has_value(), adds_up);
  if (reading.problem.has_value()) return;
  EXPECT_TRUE(reading.left == left);
  EXPECT_TRUE(reading.granted == granted);
  EXPECT_TRUE(0 <= reading.left && reading.left <= reading.granted);
  EXPECT_EQ(reading.purchased, purchased);
  // Wider than the balance, so that its least has a size.
  __int128 balance = purchased;
  EXPECT_TRUE(reading.overdrawn == (balance < 0 ? -balance : 0));
  EXPECT_EQ(reading.first.has_value(), !none);
  if (!reading.first.has_value()) return;
  EXPECT_TRUE(*reading.first < count && all[*reading.first].expires == first);
}

PROOF(ClaudeCreditProof, AReadingSumsExactlyWhatExpiresFirst) {
  std::array<Tranche, kMostTranches> all;
  for (Tranche &tranche : all) {
    tranche = {.expires = Any64("expires"),
               .remaining = static_cast<int64_t>(Any64("remaining")),
               .granted = static_cast<int64_t>(Any64("granted"))};
  }
  auto purchased = static_cast<int64_t>(Any64("purchased"));
  for (size_t count = 0; count <= kMostTranches; ++count) {
    CheckReading(all, count, purchased);
  }
}

constexpr size_t kQuoteBound = 5;
constexpr size_t kQuotedBound = CurlQuotedSize(kQuoteBound);

// What curl reads for a byte that follows a backslash.
char Escaped(char c) {
  if (c == 'n') return '\n';
  if (c == 'r') return '\r';
  if (c == 't') return '\t';
  if (c == 'v') return '\v';
  return c;
}

// What curl reads of the quoted value `quoted` into `out`, and where it ends:
// after the closing quote, or 0 without one or past the line.
struct Unquoted {
  explicit Unquoted(std::string_view quoted) {
    if (quoted.empty() || quoted[0] != '"') return;
    for (size_t i = 1; i < quoted.size(); ++i) Read(quoted[i], i);
  }

  void Read(char c, size_t at) {
    if (done) return;
    if (c == '\n' || c == '\r' || c == '\0') {
      done = true;
    } else if (!escaped && c == '"') {
      done = true;
      end = at + 1;
    } else if (!escaped && c == '\\') {
      escaped = true;
    } else {
      if (size < out.size()) out[size] = escaped ? Escaped(c) : c;
      escaped = false;
      ++size;
    }
  }

  std::array<char, kQuotedBound> out = {};
  size_t size = 0;
  size_t end = 0;
  bool done = false;
  bool escaped = false;
};

void CheckQuoting(std::string_view text) {
  std::array<char, kQuotedBound> out = {};
  std::optional<size_t> size = QuoteForCurl(text, out);
  bool has_nul = false;
  for (char c : text) has_nul = has_nul || c == '\0';
  EXPECT_EQ(size.has_value(), !has_nul);
  SOMETIMES(has_nul);
  if (!size.has_value()) return;
  Unquoted read(std::string_view(out.data(), *size));
  EXPECT_EQ(read.end, *size);
  EXPECT_EQ(read.size, text.size());
  bool same = true;
  for (size_t i = 0; i < text.size(); ++i) {
    same = same && read.out[i] == text[i];
  }
  EXPECT_TRUE(same);
  SOMETIMES(*size == kQuotedBound);
}

PROOF(ClaudeCreditProof, AQuotedValueReadsBackAsTheText) {
  AnyText<kQuoteBound> text("size");
  for (size_t size = 0; size <= kQuoteBound; ++size) {
    CheckQuoting({text.bytes.data(), size});
  }
}

}  // namespace
}  // namespace bedrock
