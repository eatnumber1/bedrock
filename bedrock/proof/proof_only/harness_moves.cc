// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The copies of stubs.cc (5), whose length crux knows only as a value: each
// byte is where memcpy(3) and memmove(3) put it, whichever way a move's two
// overlap.
//
// Not covered: more than kBytes bytes; and that ACopyIsToAnotherPlace runs the
// stand-in for memcpy: clang may make a memmove of std::ranges::copy, which
// goes through it only in Move.

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "bedrock/proof/proved_test.h"

namespace bedrock {
namespace {

// Chosen: enough for a move up and one down, by one and by two.
constexpr uint32_t kBytes = 4;
using Bytes = std::array<uint8_t, kBytes>;

Bytes AnyBytes() {
  Bytes bytes;
  for (uint8_t &byte : bytes) byte = static_cast<uint8_t>(Any32("byte"));
  return bytes;
}

void CheckMove(uint32_t from, uint32_t to) {
  Bytes before = AnyBytes();
  uint32_t length = Any32UpTo("length", kBytes - std::max(from, to));
  Bytes bytes = before;
  // Both are a memmove in libc++, of the same bytes.
  std::span<uint8_t> source = std::span(bytes).subspan(from, length);
  if (to <= from) {
    std::ranges::copy(source, std::span(bytes).subspan(to).begin());
  } else {
    std::ranges::copy_backward(source,
                               std::span(bytes).first(to + length).end());
  }
  for (uint32_t i = 0; i < kBytes; ++i) {
    bool is_moved = i >= to && i - to < length;
    EXPECT_EQ(bytes[i], before[is_moved ? i - to + from : i]);
  }
}

// (crux ends in an error of its own where the two places are values as well.)
PROOF(Moves, AMoveMayOverlap) {
  for (uint32_t from = 0; from < kBytes; ++from) {
    for (uint32_t to = 0; to < kBytes; ++to) CheckMove(from, to);
  }
}

PROOF(Moves, ACopyIsToAnotherPlace) {
  Bytes source = AnyBytes();
  Bytes before = AnyBytes();
  uint32_t length = Any32UpTo("length", kBytes);
  Bytes bytes = before;
  std::ranges::copy(std::span(source).first(length), bytes.begin());
  for (uint32_t i = 0; i < kBytes; ++i) {
    EXPECT_EQ(bytes[i], i < length ? source[i] : before[i]);
  }
}

}  // namespace
}  // namespace bedrock
