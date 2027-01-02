// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/testonly/shared_record.h"

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/status.h"
#include "bedrock/testonly/shared_trace.h"

namespace bedrock {
namespace {

constexpr std::string_view kLine = "shared_memory: ";
// The first word of each kind of line, with what follows it.
// PAIR
constexpr std::string_view kPair = "pair";
// FIRST_ACCESSES SECOND_ACCESSES BLOCKS_GIVEN
constexpr std::string_view kOrder = "order";
// ADDRESS SIZE STACK
constexpr std::string_view kBlock = "block";
// NUMBER OWNER OFFSET FIRST_USE SECOND_USE: so many, one after the other, that
// are used alike. The owner is the index of a block, or one of these.
constexpr std::string_view kBytes = "bytes";
constexpr std::string_view kMalloc = "malloc";
constexpr std::string_view kNoBlock = "none";
// LINES, those before it
constexpr std::string_view kEnd = "end";

// Addresses, in hexadecimal digits, with commas.
std::string AddressesText(const auto &addresses) {
  std::string text;
  for (uint64_t address : addresses) {
    absl::StrAppend(&text, text.empty() ? "" : ",", absl::Hex(address));
  }
  return text;
}

// `r`, `w` or `rw`, a colon, and the addresses.
std::string UseText(const ByteUse &use) {
  return absl::StrCat(use.is_read ? "r" : "", use.is_written ? "w" : "", ":",
                      AddressesText(use.places));
}

std::string OwnerText(const SharedByte &byte) {
  if (byte.block.has_value()) return absl::StrCat(*byte.block);
  return std::string(byte.is_mallocs ? kMalloc : kNoBlock);
}

// Whether `byte` is the one `distance` after `first`, and used alike.
bool Continues(const SharedByte &first, const SharedByte &byte,
               size_t distance) {
  return byte.block == first.block && byte.is_mallocs == first.is_mallocs &&
         byte.offset == first.offset + distance && byte.first == first.first &&
         byte.second == first.second;
}

// Lines of a record, and how many.
class Lines {
 public:
  void Say(const auto &...words) {
    absl::StrAppend(&text_, kLine);
    (absl::StrAppend(&text_, words), ...);
    absl::StrAppend(&text_, "\n");
    ++number_;
  }
  std::string End() && {
    Say(kEnd, " ", number_);
    return std::move(text_);
  }

 private:
  std::string text_;
  size_t number_ = 0;
};

// Reads the words of a line, each once. What is missing or is no number makes
// all of the line wrong.
class Words {
 public:
  explicit Words(std::string_view line) : words_(absl::StrSplit(line, ' ')) {}

  std::string_view Next() {
    if (next_ == words_.size()) {
      is_good_ = false;
      return "";
    }
    return words_[next_++];
  }
  uint64_t Number() { return NumberOf(Next()); }
  uint64_t Address() { return AddressOf(Next()); }

  std::vector<uint64_t> Addresses() { return AddressesOf(Next()); }
  ByteUse Use() {
    std::pair<std::string_view, std::string_view> use =
        absl::StrSplit(Next(), absl::MaxSplits(':', 1));
    std::vector<uint64_t> places = AddressesOf(use.second);
    if (places.empty() || use.first.empty()) is_good_ = false;
    return {.places = {places.begin(), places.end()},
            .is_read = use.first.starts_with('r'),
            .is_written = use.first.ends_with('w')};
  }
  // The owner of `byte`, whose block is one of `blocks`.
  void Owner(size_t blocks, SharedByte &byte) {
    std::string_view word = Next();
    if (word == kNoBlock) return;
    byte.is_mallocs = word == kMalloc;
    if (byte.is_mallocs) return;
    byte.block = NumberOf(word);
    if (*byte.block >= blocks) is_good_ = false;
  }

  // Whether all was there, and no more.
  bool AreRead() const { return is_good_ && next_ == words_.size(); }

 private:
  uint64_t NumberOf(std::string_view word) {
    uint64_t number = 0;
    if (!absl::SimpleAtoi(word, &number)) is_good_ = false;
    return number;
  }
  uint64_t AddressOf(std::string_view word) {
    uint64_t address = 0;
    if (!absl::SimpleHexAtoi(word, &address)) is_good_ = false;
    return address;
  }
  std::vector<uint64_t> AddressesOf(std::string_view word) {
    std::vector<uint64_t> addresses;
    for (std::string_view one : absl::StrSplit(word, ',', absl::SkipEmpty())) {
      addresses.push_back(AddressOf(one));
    }
    return addresses;
  }

  std::vector<std::string_view> words_;
  size_t next_ = 0;
  bool is_good_ = true;
};

class Parser {
 public:
  absl::Status Read(std::string_view line) {
    Words words(line);
    std::string_view kind = words.Next();
    if (has_ended_ || !ReadWords(kind, words) || !words.AreRead()) {
      return InternalErrorBuilder() << "not a line of a record: " << line;
    }
    if (kind != kEnd) ++lines_;
    return absl::OkStatus();
  }

  absl::StatusOr<SharedRecord> Record() && {
    if (!has_ended_ || orders_.size() != kOrders || pair_.empty()) {
      return InternalErrorBuilder()
             << "a part of a record: " << lines_ << " lines";
    }
    return SharedRecord{
        .pair = std::move(pair_),
        .orders = {std::move(orders_.front()), std::move(orders_.back())}};
  }

 private:
  bool ReadWords(std::string_view kind, Words &words) {
    if (kind == kPair && pair_.empty()) {
      pair_ = words.Next();
      return true;
    }
    if (kind == kEnd) {
      has_ended_ = true;
      return words.Number() == lines_;
    }
    if (kind == kOrder) {
      orders_.push_back({.first_accesses = words.Number(),
                         .second_accesses = words.Number(),
                         .blocks_given = words.Number()});
      return true;
    }
    if (orders_.empty()) return false;
    SharedBytes &shared = orders_.back();
    if (kind == kBlock) {
      shared.blocks.push_back({.address = words.Address(),
                               .size = words.Number(),
                               .stack = words.Addresses()});
      return true;
    }
    if (kind != kBytes) return false;
    uint64_t number = words.Number();
    SharedByte byte;
    words.Owner(shared.blocks.size(), byte);
    byte.offset = words.Address();
    byte.first = words.Use();
    byte.second = words.Use();
    for (; number > 0; --number, ++byte.offset) shared.bytes.push_back(byte);
    return true;
  }

  std::string pair_;
  std::vector<SharedBytes> orders_;
  size_t lines_ = 0;
  bool has_ended_ = false;
};

}  // namespace

std::string RenderSharedRecord(const SharedRecord &record) {
  Lines lines;
  lines.Say(kPair, " ", record.pair);
  for (const SharedBytes &shared : record.orders) {
    lines.Say(kOrder, " ", shared.first_accesses, " ", shared.second_accesses,
              " ", shared.blocks_given);
    for (const HeapBlock &block : shared.blocks) {
      lines.Say(kBlock, " ", absl::Hex(block.address), " ", block.size, " ",
                AddressesText(block.stack));
    }
    for (auto first = shared.bytes.begin(); first != shared.bytes.end();) {
      auto after = std::next(first);
      size_t number = 1;
      while (after != shared.bytes.end() && Continues(*first, *after, number)) {
        ++after;
        ++number;
      }
      lines.Say(kBytes, " ", number, " ", OwnerText(*first), " ",
                absl::Hex(first->offset), " ", UseText(first->first), " ",
                UseText(first->second));
      first = after;
    }
  }
  return std::move(lines).End();
}

absl::StatusOr<SharedRecord> ParseSharedRecord(std::string_view text) {
  Parser parser;
  for (std::string_view line : absl::StrSplit(text, '\n')) {
    // A console ends its lines with `\r\n`.
    line = absl::StripTrailingAsciiWhitespace(line);
    if (!absl::ConsumePrefix(&line, kLine)) continue;
    RETURN_IF_ERROR(parser.Read(line));
  }
  return std::move(parser).Record();
}

}  // namespace bedrock
