// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/log_buffer.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "bedrock/proof/proved_test.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

constexpr size_t kRoom = 4;
constexpr size_t kLines = 3;
// A line may be longer than the whole buffer.
constexpr uint32_t kLengths = kRoom + 2;

// a == b, which the compiler does not learn from: it would put the unknown one
// for the known one in what depends on the answer.
[[clang::optnone, gnu::noinline]] bool Same(uint32_t a, uint32_t b) {
  return a == b;
}

// Three lines of `lengths` go in, and then the buffer is used again.
void AddAll(const std::array<size_t, kLines> &lengths) {
  std::array<std::string_view, kLines> words = {"aaaaa", "bbbbb", "ccccc"};
  LogBuffer<kRoom> buffer;
  EXPECT_TRUE(buffer.empty());
  std::array<char, kRoom> kept = {};
  size_t size = 0;
  uint64_t lost = 0;
  for (size_t i = 0; i < kLines; ++i) {
    std::string_view line = words.at(i).substr(0, lengths.at(i));
    buffer.Add(line);
    if (lost > 0 || size + line.size() > kRoom) {
      ++lost;
      continue;
    }
    for (char each : line) kept.at(size++) = each;
  }
  SOMETIMES(lost == 0 && size == kRoom);
  SOMETIMES(lost == 2);
  EXPECT_EQ(buffer.lost(), lost);
  EXPECT_EQ(buffer.text().size(), size);
  size_t differ = 0;
  for (size_t i = 0; i < size; ++i) {
    differ += buffer.text()[i] == kept.at(i) ? 0 : 1;
  }
  EXPECT_EQ(differ, 0U);
  bool nothing = size == 0 && lost == 0;
  EXPECT_EQ(buffer.empty(), nothing);
  buffer.Clear();
  EXPECT_TRUE(buffer.empty() && buffer.text().empty());
}

// Not covered: another room, and more lines than three. No line depends on how
// large the room is, and what a line does depends on the sum of those before it
// and on whether one was lost, which two lines make every value of.
PROVED_TEST(LogBufferTest, KeepsWholeLinesInOrderAndCountsTheRest) {
  uint32_t any_first = Any32UpTo("first", kLengths - 1);
  uint32_t any_second = Any32UpTo("second", kLengths - 1);
  uint32_t any_third = Any32UpTo("third", kLengths - 1);
  for (uint32_t number = 0; number < kLengths * kLengths * kLengths; ++number) {
    uint32_t first = number / kLengths / kLengths;
    uint32_t second = number / kLengths % kLengths;
    uint32_t third = number % kLengths;
    if (!Same(first, any_first) || !Same(second, any_second) ||
        !Same(third, any_third)) {
      continue;
    }
    AddAll({first, second, third});
  }
}

}  // namespace
}  // namespace bedrock
