// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What a proof over the memchr of stubs.cc may know of its answers is true of
// the real one, which gtest runs this over.
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include "bedrock/proof/proved_test.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

char AnyByte() { return static_cast<char>(Any32UpTo("byte", UINT8_MAX)); }

// Where memchr finds `byte`, which is what libc++'s find calls.
size_t Find(std::span<const char> bytes, char byte) {
  return std::string_view(bytes.data(), bytes.size()).find(byte);
}

PROVED_TEST(MemchrStubTest, AnAnswerIsOfTheBytesThatAreThereThen) {
  char byte = AnyByte();
  auto other = static_cast<char>(byte ^ 1);
  std::array<char, 2> bytes = {byte, other};
  auto length = Any32UpTo("length", bytes.size());
  std::span<const char> searched = std::span(bytes).first(length);
  size_t before = Find(searched, byte);
  bytes[0] = other;
  size_t after = Find(searched, byte);
  EXPECT_TRUE(before == 0 || before == std::string_view::npos);
  EXPECT_EQ(after, std::string_view::npos);
  SOMETIMES(before != after);
}

// Chosen: enough for an answer with bytes on both sides.
constexpr size_t kBytes = 4;
// Chosen: a proof may ask many times of the same bytes.
constexpr int kMoreCalls = 8;

PROVED_TEST(MemchrStubTest, TheSameBytesHaveTheSameAnswer) {
  std::array<char, kBytes> bytes = {AnyByte(), AnyByte(), AnyByte(), AnyByte()};
  char byte = AnyByte();
  auto length = Any32UpTo("length", bytes.size() - 1);
  std::span<const char> searched = std::span(bytes).first(length);
  size_t before = Find(searched, byte);
  for (int i = 0; i < kMoreCalls; ++i) {
    // Behind what is searched; without a write, clang makes the calls one.
    bytes[length] = static_cast<char>(byte ^ i);
    size_t after = Find(searched, byte);
    EXPECT_EQ(after, before);
  }
  SOMETIMES(before == std::string_view::npos);
  SOMETIMES(before == 1);
}

}  // namespace
}  // namespace bedrock
