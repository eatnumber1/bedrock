// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The walk over what getdents64(2) wrote (bedrock/dirents.h). Proved for any
// kMost bytes or fewer, so for up to two records, whatever is malformed in them
// or behind them:
// - each record is visited once, in the order of the buffer, with its own
//   number, offset and type, and with its name up to the first NUL;
// - ForEachDirent and ForEachDirentName leave out "." and "..", and no other;
// - the walk succeeds if it comes to the end of the bytes. Else it stops at the
//   first malformed record, which it does not visit, with an EIO that is
//   dcfs's own;
// - it reads nothing past the end. The bytes are the last of their object, so
//   crux refuses such a read.
//
// (The two that leave names out get kMost bytes, not fewer: they are
// ForEveryDirent, and crux takes far longer to find a mistake in fewer.)
//
// Not covered: a third record, a name of more than 24 bytes, and what the error
// says.
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include "absl/base/attributes.h"
#include "absl/status/status.h"
#include "bedrock/dirents.h"
#include "bedrock/proof/proved_test.h"
#include "bedrock/status.h"
#include "bedrock/syscalls_proof/any_bytes.h"

namespace bedrock {
namespace {

// A record has 20 bytes at the least: two of them, and a rest.
constexpr size_t kMost = 44;
constexpr size_t kMostRecords = 2;

// Where the kernel puts each field (include/linux/dirent.h:linux_dirent64,
// Linux v6.18), little end first.
constexpr size_t kNextAt = 8;
constexpr size_t kLengthAt = 16;
constexpr size_t kTypeAt = 18;
constexpr size_t kNameAt = 19;

using Bytes = std::array<char, kMost>;

constexpr size_t kByteBits = 8;

uint64_t Number(const Bytes &bytes, size_t at, size_t size) {
  uint64_t number = 0;
  for (size_t i = 0; i < size; ++i) {
    number |= uint64_t{static_cast<uint8_t>(bytes[at + i])} << (kByteBits * i);
  }
  return number;
}

struct Record {
  size_t at = 0;
  size_t name_size = 0;
};

// What a walk has to visit, and whether it comes to the end.
struct Expected {
  std::array<Record, kMostRecords> records = {};
  size_t count = 0;
  bool whole = false;
};

// Whether the name of `size` bytes at `name` is "." or "..".
bool IsDots(const Bytes &bytes, size_t name, size_t size) {
  return (size == 1 && bytes[name] == '.') ||
         (size == 2 && bytes[name] == '.' && bytes[name + 1] == '.');
}

Expected ExpectedOf(const Bytes &bytes, size_t at, bool with_dots) {
  Expected expected;
  while (at < kMost) {
    size_t left = kMost - at;
    if (left < kNameAt) return expected;
    size_t length = Number(bytes, at + kLengthAt, 2);
    if (length > left) return expected;
    size_t end = kNameAt;
    while (end < length && bytes[at + end] != '\0') ++end;
    if (end >= length) return expected;
    size_t name_size = end - kNameAt;
    if (with_dots || !IsDots(bytes, at + kNameAt, name_size)) {
      expected.records[expected.count++] = {.at = at, .name_size = name_size};
    }
    at += length;
  }
  expected.whole = true;
  return expected;
}

Bytes AnyBytes() {
  Bytes bytes = {};
  FillWithAnyBytes(bytes);
  return bytes;
}

// The walk gets the last `size` of `bytes`, which are an object of their own.
struct Listing {
  Listing(const Bytes &all ABSL_ATTRIBUTE_LIFETIME_BOUND, size_t size,
          bool with_dots)
      : bytes(all),
        start(kMost - size),
        expected(ExpectedOf(all, start, with_dots)) {}
  std::span<const char> records() const {
    return std::span<const char>(bytes).subspan(start);
  }

  const Bytes &bytes;
  size_t start;
  Expected expected;
  size_t visits = 0;
};

// One visit. Gives where its record lies.
size_t CheckVisit(Listing &listing, std::string_view name) {
  Record record = listing.expected.records[listing.visits++];
  EXPECT_TRUE(name.data() == &listing.bytes[record.at + kNameAt]);
  EXPECT_EQ(name.size(), record.name_size);
  return record.at;
}

void CheckEnd(const Listing &listing, const absl::Status &walked) {
  EXPECT_EQ(listing.visits, listing.expected.count);
  EXPECT_EQ(walked.ok(), listing.expected.whole);
  if (!walked.ok()) {
    EXPECT_EQ(CarriedErrno(walked), EIO);
    EXPECT_TRUE(ProducedByDcfs(walked));
  }
  SOMETIMES(walked.ok() && listing.visits == kMostRecords);
  SOMETIMES(!walked.ok() && listing.visits == kMostRecords);
}

PROOF(DirentsProofTest, EveryRecord) {
  Bytes bytes = AnyBytes();
  Listing listing(bytes, Any32UpTo("size", kMost), /*with_dots=*/true);
  absl::Status walked =
      ForEveryDirent(listing.records(), [&](const Dirent &dirent) {
        size_t at = CheckVisit(listing, dirent.name);
        EXPECT_EQ(dirent.ino, Number(listing.bytes, at, 8));
        EXPECT_EQ(static_cast<uint64_t>(dirent.next),
                  Number(listing.bytes, at + kNextAt, 8));
        EXPECT_EQ(dirent.type, Number(listing.bytes, at + kTypeAt, 1));
      });
  CheckEnd(listing, walked);
}

PROOF(DirentsProofTest, EachButTheDots) {
  Bytes bytes = AnyBytes();
  Listing listing(bytes, kMost, /*with_dots=*/false);
  absl::Status walked = ForEachDirent(
      listing.records(), [&](uint64_t ino, std::string_view name) {
        size_t at = CheckVisit(listing, name);
        EXPECT_EQ(ino, Number(listing.bytes, at, 8));
      });
  CheckEnd(listing, walked);
}

PROOF(DirentsProofTest, NamesButTheDots) {
  Bytes bytes = AnyBytes();
  Listing listing(bytes, kMost, /*with_dots=*/false);
  absl::Status walked = ForEachDirentName(
      listing.records(),
      [&](std::string_view name) { CheckVisit(listing, name); });
  CheckEnd(listing, walked);
}

}  // namespace
}  // namespace bedrock
