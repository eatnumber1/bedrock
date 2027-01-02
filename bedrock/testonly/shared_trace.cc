// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/testonly/shared_trace.h"

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <string_view>
#include <utility>

#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/log/check.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/status.h"

namespace bedrock {
namespace {

// chosen: fewer than any request of a server has, and more than AnswerInTurn
// runs between its marks, which is 57.
constexpr uint64_t kLeastInstructions = 100;

uint64_t Hex(std::string_view digits) {
  uint64_t number = 0;
  CHECK(absl::SimpleHexAtoi(digits, &number)) << digits;
  return number;
}

// The text after `**123** ` or `==123== `, which begin the lines that aren't of
// the trace.
std::optional<std::string_view> MessageOf(std::string_view line) {
  if (!line.starts_with("**") && !line.starts_with("==")) return std::nullopt;
  size_t space = line.find(' ');
  if (space == std::string_view::npos) return "";
  return line.substr(space + 1);
}

}  // namespace

void SharedTrace::Read(std::string_view line) {
  if (std::optional<std::string_view> message = MessageOf(line)) {
    ReadMessage(*message);
    return;
  }
  // `I  ADDRESS,SIZE`, ` L ADDRESS,SIZE`, and S and M as L.
  constexpr size_t kOperands = 3;
  if (line.size() <= kOperands) return;
  char kind = line.front() == ' ' ? line[1] : line.front();
  if (line[kOperands - 1] != ' ') return;
  if (kind != 'I' && kind != 'L' && kind != 'S' && kind != 'M') return;
  ReadAccess(kind, line.substr(kOperands));
}

void SharedTrace::ReadMessage(std::string_view message) {
  if (in_stack_ && message.starts_with(' ')) {
    // `   at 0xADDRESS: FUNCTION (FILE:LINE)`, or `by`.
    std::pair<std::string_view, std::string_view> line = absl::StrSplit(
        absl::StripLeadingAsciiWhitespace(message), absl::MaxSplits(' ', 1));
    std::string_view address = line.second.substr(0, line.second.find(':'));
    if (address.starts_with("0x")) {
      // Within the call, and not after it.
      blocks_.back().stack.push_back(Hex(address) - 1);
    }
    return;
  }
  in_stack_ = false;
  message = absl::StripAsciiWhitespace(message);
  if (message == kFirstRequest) {
    running_ = &first_;
  } else if (message == kSecondRequest) {
    running_ = &second_;
  } else if (message == kRequestEnd) {
    running_ = nullptr;
  } else if (absl::ConsumePrefix(&message, kBlockGiven)) {
    std::pair<std::string_view, std::string_view> block = absl::StrSplit(
        absl::StripLeadingAsciiWhitespace(message), absl::MaxSplits(' ', 1));
    HeapBlock given = {.address = Hex(block.first), .size = Hex(block.second)};
    held_[given.address] = blocks_.size();
    blocks_.push_back(std::move(given));
    in_stack_ = true;
  } else if (absl::ConsumePrefix(&message, kBlockTaken)) {
    held_.erase(Hex(absl::StripAsciiWhitespace(message)));
  }
}

void SharedTrace::ReadAccess(char kind, std::string_view operands) {
  std::pair<std::string_view, std::string_view> operand =
      absl::StrSplit(operands, absl::MaxSplits(',', 1));
  uint64_t address = Hex(operand.first);
  if (kind == 'I') {
    place_ = address;
    if (running_ != nullptr) ++running_->instructions;
    return;
  }
  if (running_ == nullptr) return;
  ++running_->accesses;
  uint64_t size = 0;
  CHECK(absl::SimpleAtoi(operand.second, &size)) << operands;
  std::optional<size_t> block = BlockAt(address);
  for (uint64_t at = address; at < address + size; ++at) {
    auto &[blocks, use] = running_->bytes[at];
    blocks.insert(block);
    use.places.insert(place_);
    // M reads and then writes.
    use.is_read = use.is_read || kind != 'S';
    use.is_written = use.is_written || kind != 'L';
  }
}

std::optional<size_t> SharedTrace::BlockAt(uint64_t address) const {
  auto after = held_.upper_bound(address);
  if (after == held_.begin()) return std::nullopt;
  auto [start, index] = *std::prev(after);
  if (address - start >= blocks_[index].size) return std::nullopt;
  return index;
}

SharedByte SharedTrace::Owned(uint64_t address, const Use &first,
                              const Use &second) const {
  // While malloc works, a block is no block for a moment. So it is enough if
  // both used the same one.
  for (std::optional<size_t> block : first.blocks) {
    if (block.has_value() && second.blocks.contains(block)) {
      return {.block = block, .offset = address - blocks_[*block].address};
    }
  }
  absl::btree_set<std::optional<size_t>> none = {std::nullopt};
  return {.is_mallocs = first.blocks != none || second.blocks != none,
          .offset = address};
}

absl::Status SharedTrace::Check() const {
  if (first_.instructions < kLeastInstructions ||
      second_.instructions < kLeastInstructions) {
    return InternalErrorBuilder()
           << "a request did nothing: the first had " << first_.instructions
           << " instructions and the second " << second_.instructions;
  }
  // Each has at least a stack.
  if (first_.bytes.empty() || second_.bytes.empty()) {
    return InternalErrorBuilder() << "the log has no memory of a request";
  }
  if (running_ != nullptr) {
    return InternalErrorBuilder() << "the log ends within a request";
  }
  return absl::OkStatus();
}

absl::StatusOr<SharedBytes> SharedTrace::Shared() && {
  RETURN_IF_ERROR(Check());
  SharedBytes shared = {.first_accesses = first_.accesses,
                        .second_accesses = second_.accesses,
                        .blocks_given = blocks_.size()};
  // The index in `shared` of each block that is there.
  absl::btree_map<size_t, size_t> kept;
  for (auto &[address, first] : first_.bytes) {
    auto found = second_.bytes.find(address);
    if (found == second_.bytes.end()) continue;
    Use &second = found->second;
    if (!first.use.is_written && !second.use.is_written) continue;
    SharedByte byte = Owned(address, first, second);
    byte.first = std::move(first.use);
    byte.second = std::move(second.use);
    if (byte.block.has_value()) {
      auto [index, is_new] = kept.try_emplace(*byte.block, kept.size());
      if (is_new) shared.blocks.push_back(blocks_[*byte.block]);
      byte.block = index->second;
    }
    shared.bytes.push_back(std::move(byte));
  }
  return shared;
}

}  // namespace bedrock
