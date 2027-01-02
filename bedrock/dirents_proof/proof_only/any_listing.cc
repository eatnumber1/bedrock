// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The walk over what getdents64(2) wrote (bedrock/dirents.h), for any bytes:
// any number of records, whatever is malformed in them or behind them.
#include <array>
#include <bit>
#include <cerrno>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <span>
#include <string_view>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/strings/numbers.h"
#include "bedrock/abseil_proof/proof_only/fast_int_to_buffer.h"
#include "bedrock/dirents.h"
#include "bedrock/proof/guaranteed.h"
#include "bedrock/span_of.h"

template struct bedrock::StandInFor<
    static_cast<bedrock::WritesNumber<uint64_t> *>(
        &absl::numbers_internal::FastIntToBuffer)>;

namespace bedrock {
namespace {

// Where the kernel puts each field, little end first.
// source: include/linux/dirent.h:linux_dirent64, Linux v6.18: d_off.
constexpr size_t kNextAt = 8;
// source: the same: d_reclen.
constexpr size_t kLengthAt = 16;
// source: the same: d_type.
constexpr size_t kTypeAt = 18;
// source: the same: d_name.
constexpr size_t kNameAt = 19;

// Asks for all of them at once, where && makes a way for each.
bool All(std::same_as<bool> auto... each) {
  return (static_cast<uint32_t>(each) & ...) != 0;
}

// The same of ||.
bool Any(std::same_as<bool> auto... each) {
  return (static_cast<uint32_t>(each) | ...) != 0;
}

using Records = std::span<const char>;

// chosen: far more than any caller's buffer has.
constexpr size_t kMost = size_t{1} << 20;

size_t LengthAt(Records bytes, size_t at) {
  return Load<uint16_t>(bytes.subspan(at + kLengthAt));
}

// Whether a record's length can be at `at`, and is that of a whole record with
// more than `head` bytes.
bool IsWholeAt(Records bytes, size_t at, size_t head) {
  size_t left = bytes.size() - at;
  if (Any(at >= bytes.size(), left <= head)) return false;
  size_t length = LengthAt(bytes, at);
  return All(length > head, length <= left);
}

// Where a walk is that came to another record than it had to. No listing is so
// long.
constexpr size_t kLost = SIZE_MAX;

// Where the record of a visited name is.
size_t RecordOf(Records listing, std::string_view name) {
  return static_cast<size_t>(name.data() - listing.data()) - kNameAt;
}

// Whether `name` is that of a whole record at `at`. A claim of its byte `any`
// is one of each byte.
bool IsNameAt(Records bytes, size_t at, size_t any, std::string_view name) {
  if (!IsWholeAt(bytes, at, kNameAt)) return false;
  if (name.size() >= LengthAt(bytes, at) - kNameAt) return false;
  // The NUL that ends the name, for one that is not in it.
  size_t in_name = any < name.size() ? any : name.size();
  return All(RecordOf(bytes, name) == at,
             bytes[at + kNameAt + name.size()] == '\0',
             Any(any >= name.size(), bytes[at + kNameAt + in_name] != '\0'));
}

// Whether `dirent` is that record, with what is in it.
bool IsRecordAt(Records bytes, size_t at, size_t any, const Dirent &dirent) {
  return IsNameAt(bytes, at, any, dirent.name) &&
         All(dirent.ino == Load<uint64_t>(bytes.subspan(at)),
             dirent.next == Load<int64_t>(bytes.subspan(at + kNextAt)),
             dirent.type == Load<uint8_t>(bytes.subspan(at + kTypeAt)));
}

// `number` if `condition`, else 0. With ?: a proof has a way for each.
size_t If(bool condition, size_t number) {
  return number & (size_t{0} - size_t{condition});
}

// The whole buffer that `bytes` are the end of: its first byte can be read in
// place of one that is not there.
Records WholeOf(Records bytes) {
  return SpanOf(
      std::prev(bytes.data(), static_cast<ptrdiff_t>(kMost - bytes.size())),
      kMost);
}

// The length of a record at `at` that has more than `head` bytes, else 0.
size_t WholeLengthAt(Records bytes, size_t at, size_t head) {
  size_t left = bytes.size() - at;
  bool is_there = All(at <= bytes.size(), left > head);
  size_t begin = kMost - bytes.size();
  size_t length = LengthAt(WholeOf(bytes), If(is_there, begin + at));
  return If(All(is_there, length > head, length <= left), length);
}

// The length of the record at `at` if it is that of the directory or of its
// parent, else 0.
size_t DotsAt(Records bytes, size_t at) {
  constexpr size_t kSecond = kNameAt + 1;
  size_t length = WholeLengthAt(bytes, at, kSecond);
  Records all = WholeOf(bytes);
  size_t begin = kMost - bytes.size() + at;
  bool has_third = length > kSecond + 1;
  char first = all[If(length != 0, begin + kNameAt)];
  char second = all[If(length != 0, begin + kSecond)];
  char third = all[If(has_third, begin + kSecond + 1)];
  return If(
      All(length != 0, first == '.',
          Any(second == '\0', All(has_third, second == '.', third == '\0'))),
      length);
}

bool IsDotsAt(Records bytes, size_t at) { return DotsAt(bytes, at) != 0; }

// The same two as one would read them: a way for each case. DotsAreAsRead.
bool IsReadAsDots(Records bytes, size_t at) {
  if (!IsWholeAt(bytes, at, kNameAt + 1)) return false;
  if (bytes[at + kNameAt] != '.') return false;
  char second = bytes[at + kNameAt + 1];
  if (second == '\0') return true;
  if (second != '.' || LengthAt(bytes, at) <= kNameAt + 2) return false;
  return bytes[at + kNameAt + 2] == '\0';
}

size_t PastWhatIsReadAsDots(Records bytes, size_t at) {
  return IsReadAsDots(bytes, at) ? at + LengthAt(bytes, at) : at;
}

// Whether no record is at `at`, where bytes are left.
bool IsMalformedAt(Records bytes, size_t at, size_t any) {
  if (at >= bytes.size()) return false;
  if (!IsWholeAt(bytes, at, kNameAt)) return true;
  return any >= LengthAt(bytes, at) - kNameAt ||
         bytes[at + kNameAt + any] != '\0';
}

// The next record after the one at `at` if that is "." or "..", else `at`.
size_t PastDots(Records bytes, size_t at) { return at + DotsAt(bytes, at); }

// Whether only "." and ".." are from `at` to `next`, or more than two of them
// begin at `at`. How many there are would take a loop, and a proof of it an
// invariant of its own, so nothing is claimed of so many. A directory has two.
bool OnlyDotsAreBetween(Records bytes, size_t at, size_t next) {
  size_t second = PastDots(bytes, at);
  size_t third = PastDots(bytes, second);
  return All(at <= bytes.size(), Any(next == at, next == second, next == third,
                                     IsDotsAt(bytes, third)));
}

// Whether a malformed record is behind at most two of them.
bool IsMalformedBehindDots(Records bytes, size_t at, size_t any) {
  if (at > bytes.size()) return false;
  size_t third = PastDots(bytes, PastDots(bytes, at));
  return IsDotsAt(bytes, third) || IsMalformedAt(bytes, third, any);
}

// Whether a walk that has come to `at` may have ended with `walked`.
bool IsRightAtTheEnd(Records bytes, size_t at, size_t any,
                     const absl::Status &walked) {
  if (walked.ok()) return at == bytes.size();
  return at != kLost && IsMalformedAt(bytes, at, any);
}

// Whether `records` are what is left of `listing` behind `now`. No All():
// what is claimed on its own is used in all that comes after it.
bool IsRest(Records listing, size_t now, Records records) {
  return now <= listing.size() && records.size() == listing.size() - now &&
         records.data() == listing.subspan(now).data();
}

}  // namespace

// Whatever may be in a buffer. The walk gets the last bytes of one, so that a
// read past the end is one past a variable's.
// NOLINTNEXTLINE(misc-use-internal-linkage): the predicates below are given it.
struct Buffer {
  std::array<char, kMost> bytes;
};

// What C says of these two, for the texts that dirents.h has: their turns are
// followed one by one.
// NOLINTBEGIN(misc-use-internal-linkage): the linker resolves the names.
size_t LengthOf(const void *absl_nonnull text) __asm__("strlen");
size_t LengthOf(const void *absl_nonnull text) {
  const auto *first = static_cast<const unsigned char *absl_nonnull>(text);
  size_t length = 0;
  while (SpanOf(first, length + 1).back() != 0) ++length;
  return length;
}

int OrderOf(const void *absl_nonnull a, const void *absl_nonnull b,
            size_t n) __asm__("memcmp");
int OrderOf(const void *absl_nonnull a, const void *absl_nonnull b, size_t n) {
  auto left = SpanOf(static_cast<const unsigned char *absl_nonnull>(a), n);
  auto right = SpanOf(static_cast<const unsigned char *absl_nonnull>(b), n);
  for (size_t i = 0; i < n; ++i) {
    if (left[i] != right[i]) return left[i] < right[i] ? -1 : 1;
  }
  return 0;
}

// memchr, by where it finds the byte: IsFirst is what C says of it. So what it
// returns is seen to be in `bytes`.
extern "C" size_t WhereFirst(const void *absl_nonnull bytes, int byte,
                             size_t size);
const void *absl_nullable FindFirst(const void *absl_nonnull bytes, int byte,
                                    size_t size) __asm__("memchr");
const void *absl_nullable FindFirst(const void *absl_nonnull bytes, int byte,
                                    size_t size) {
  size_t at = WhereFirst(bytes, byte, size);
  if (at >= size) return nullptr;
  const auto *first = static_cast<const unsigned char *absl_nonnull>(bytes);
  return SpanOf(first, size).subspan(at).data();
}
// NOLINTEND(misc-use-internal-linkage)

// What each claim's walk calls. It says by `*at` what was visited: that is
// behind the last record, or kLost.
// NOLINTBEGIN(misc-use-internal-linkage): any_listing.txt names the walks with
// these.
struct ToEach {
  const Records *absl_nonnull listing;
  size_t any;
  size_t *absl_nonnull at;

  void operator()(const Dirent &dirent) const {
    bool is_next = IsRecordAt(*listing, *at, any, dirent);
    *at = is_next ? *at + LengthAt(*listing, *at) : kLost;
  }
};

struct ToNoDots {
  const Records *absl_nonnull listing;
  size_t any;
  size_t *absl_nonnull at;

  void operator()(uint64_t ino, std::string_view name) const {
    size_t next = RecordOf(*listing, name);
    bool is_right = *at <= next && IsNameAt(*listing, next, any, name) &&
                    All(!IsDotsAt(*listing, next),
                        ino == Load<uint64_t>(listing->subspan(next)));
    *at = is_right ? next + LengthAt(*listing, next) : kLost;
  }
  void operator()(std::string_view name) const {
    size_t next = RecordOf(*listing, name);
    bool is_right = *at <= next && IsNameAt(*listing, next, any, name) &&
                    !IsDotsAt(*listing, next);
    *at = is_right ? next + LengthAt(*listing, next) : kLost;
  }
};

struct ToAllButDots {
  const Records *absl_nonnull listing;
  size_t *absl_nonnull at;

  void operator()(uint64_t /*ino*/, std::string_view name) const {
    (*this)(name);
  }
  void operator()(std::string_view name) const {
    size_t next = RecordOf(*listing, name);
    bool is_next = OnlyDotsAreBetween(*listing, *at, next);
    *at = is_next ? next + LengthAt(*listing, next) : kLost;
  }
};
// NOLINTEND(misc-use-internal-linkage)

// The names that any_listing.txt has.
extern "C" {
bool IsThere(const Buffer &any_bytes, size_t start);
bool IsRightSoFar(const Records &listing, size_t at, const Records &records);
size_t BytesLeft(const Records &records);
bool IsRightButForDots(const Records &listing, size_t at,
                       const Records &records);
bool IsFirst(const void *absl_nonnull bytes, int byte, size_t size, size_t at,
             size_t any);
bool IsOfInputOrOutput(int error_number);
bool IsAnError(const absl::Status &made, int error_number,
               std::string_view message);
bool DotsAreAsRead(const Buffer &any_bytes, size_t start, size_t at);
bool EachIsVisited(const Buffer &any_bytes, size_t start, size_t any);
bool IsBehind(const Records &listing, size_t at, const Records &records);
bool NoDotsAreVisited(const Buffer &any_bytes, size_t start, size_t any);
bool OnlyDotsAreLeftOut(const Buffer &any_bytes, size_t start, size_t any);
bool OnlyDotsAreLeftOutBeforeAnError(const Buffer &any_bytes, size_t start,
                                     size_t any);
bool NoDotsAreNamed(const Buffer &any_bytes, size_t start, size_t any);
bool OnlyDotsAreNotNamed(const Buffer &any_bytes, size_t start, size_t any);
}

bool IsThere(const Buffer &any_bytes, size_t start) {
  auto begin = std::bit_cast<uintptr_t>(&any_bytes);
  return All(begin != 0, begin <= PTRDIFF_MAX, start <= kMost);
}

// At each turn of the walk.
bool IsRightSoFar(const Records &listing, size_t at, const Records &records) {
  return IsRest(listing, at, records);
}

// What is less after each turn, so that there is a last one.
size_t BytesLeft(const Records &records) { return records.size(); }

// Whether the first `byte` is at `at`, or `at` is `size` and there is none.
// What it says of the byte `any` it says of each. The two that tell "." and
// ".." from other names are asked for, too.
bool IsFirst(const void *absl_nonnull bytes, int byte, size_t size, size_t at,
             size_t any) {
  auto all =
      SpanOf(static_cast<const unsigned char *absl_nonnull>(bytes), size);
  auto wanted = static_cast<unsigned char>(byte);
  if (at > size || (at < size && all[at] != wanted)) return false;
  auto is_other = [&](size_t i) {
    return Any(i >= at, all[i < at ? i : 0] != wanted);
  };
  return at == 0 || All(is_other(any), is_other(1), is_other(2));
}

// What a malformed record is told as.
bool IsOfInputOrOutput(int error_number) { return error_number == EIO; }

// Of what an errno makes. The word of an error is never that of OK.
bool IsAnError(const absl::Status &made, int /*error_number*/,
               std::string_view /*message*/) {
  return !made.ok();
}

// What the claims below say of "." and "..", for a record anywhere, or none.
bool DotsAreAsRead(const Buffer &any_bytes, size_t start, size_t at) {
  Buffer buffer = any_bytes;
  Records listing = Records(buffer.bytes).subspan(start);
  return All(IsDotsAt(listing, at) == IsReadAsDots(listing, at),
             PastDots(listing, at) == PastWhatIsReadAsDots(listing, at));
}

bool EachIsVisited(const Buffer &any_bytes, size_t start, size_t any) {
  Buffer buffer = any_bytes;
  Records listing = Records(buffer.bytes).subspan(start);
  size_t at = 0;
  absl::Status walked = ForEveryDirent(
      listing, ToEach{.listing = &listing, .any = any, .at = &at});
  return IsRightAtTheEnd(listing, at, any, walked);
}

// The same for a walk that leaves out "." and "..": `at` is behind the last
// record that was visited.
bool IsRightButForDots(const Records &listing, size_t at,
                       const Records &records) {
  size_t now = listing.size() - records.size();
  return IsRest(listing, now, records) && OnlyDotsAreBetween(listing, at, now);
}

// Whether `records` are the last of `listing`, from `at` or behind it.
bool IsBehind(const Records &listing, size_t at, const Records &records) {
  size_t now = listing.size() - records.size();
  return IsRest(listing, now, records) && at <= now;
}

bool NoDotsAreVisited(const Buffer &any_bytes, size_t start, size_t any) {
  Buffer buffer = any_bytes;
  Records listing = Records(buffer.bytes).subspan(start);
  size_t at = 0;
  absl::Status walked = ForEachDirent(
      listing, ToNoDots{.listing = &listing, .any = any, .at = &at});
  // kLost is far behind the end.
  if (walked.ok()) return at <= listing.size();
  return at != kLost;
}

// This and the next one are one claim, in two proofs as it takes long. They ask
// the same `if`: this one is of each walk for which it is true, and the other
// of each for which it is not. So both together say it of every walk. `any` is
// for IsFirst, which takes it of each claim.
bool OnlyDotsAreLeftOut(const Buffer &any_bytes, size_t start,
                        [[maybe_unused]] size_t any) {
  Buffer buffer = any_bytes;
  Records listing = Records(buffer.bytes).subspan(start);
  size_t at = 0;
  absl::Status walked =
      ForEachDirent(listing, ToAllButDots{.listing = &listing, .at = &at});
  if (walked.ok()) return OnlyDotsAreBetween(listing, at, listing.size());
  return true;
}

bool OnlyDotsAreLeftOutBeforeAnError(const Buffer &any_bytes, size_t start,
                                     size_t any) {
  Buffer buffer = any_bytes;
  Records listing = Records(buffer.bytes).subspan(start);
  size_t at = 0;
  absl::Status walked =
      ForEachDirent(listing, ToAllButDots{.listing = &listing, .at = &at});
  if (walked.ok()) return true;
  return IsMalformedBehindDots(listing, at, any);
}

bool NoDotsAreNamed(const Buffer &any_bytes, size_t start, size_t any) {
  Buffer buffer = any_bytes;
  Records listing = Records(buffer.bytes).subspan(start);
  size_t at = 0;
  absl::Status walked = ForEachDirentName(
      listing, ToNoDots{.listing = &listing, .any = any, .at = &at});
  // kLost is far behind the end.
  if (walked.ok()) return at <= listing.size();
  return at != kLost;
}

bool OnlyDotsAreNotNamed(const Buffer &any_bytes, size_t start, size_t any) {
  Buffer buffer = any_bytes;
  Records listing = Records(buffer.bytes).subspan(start);
  size_t at = 0;
  absl::Status walked =
      ForEachDirentName(listing, ToAllButDots{.listing = &listing, .at = &at});
  if (walked.ok()) return OnlyDotsAreBetween(listing, at, listing.size());
  return IsMalformedBehindDots(listing, at, any);
}

}  // namespace bedrock
