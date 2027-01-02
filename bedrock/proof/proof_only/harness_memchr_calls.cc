// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// One call of memchr more than the stand-in of stubs.cc keeps answers for.
#include <array>
#include <cstddef>
#include <string_view>

#include "bedrock/proof/proved_test.h"

namespace bedrock {
namespace {

// stubs.cc:kMostAnswers, and one.
constexpr size_t kCalls = 65;

PROOF(MemchrCalls, OneTooMany) {
  // Each call is of a place of its own, so that no two are compared.
  std::array<char, kCalls + 1> bytes = {};
  for (char &byte : bytes) byte = static_cast<char>(Any32("byte"));
  for (size_t i = 0; i < kCalls; ++i) {
    // Two bytes: of one, clang makes a comparison.
    std::string_view two =
        std::string_view(bytes.data(), bytes.size()).substr(i, 2);
    EXPECT_TRUE(two.find('a') != two.size());
  }
}

}  // namespace
}  // namespace bedrock
