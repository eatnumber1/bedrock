// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Random functions do the same with the pass and without it, as the machine
// runs them. So it also tests what AddressCheck relies on: that an address is
// the same wherever it is calculated, and what LLVM makes of the new ones.
//
// No proof, and none tried: AddressCheck proves each of these functions as it
// is compiled, and what LLVM does after that is not in the source here.
#include "tools/sink_addresses/testonly/random_functions.h"

#include <array>
#include <cstdint>
#include <random>
#include <vector>

#include "absl/base/no_destructor.h"
#include "absl/functional/function_ref.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

// The places that Use was given.
std::vector<uint64_t> &Used() {
  static absl::NoDestructor<std::vector<uint64_t>> used;
  return *used;
}

uint64_t Number(const uint64_t *_Nullable place) {
  return reinterpret_cast<uintptr_t>(place);
}

// What a function leaves: the places that it used, and then what is in both
// parts. Nothing if there is no such function.
std::vector<uint64_t> Left(
    absl::FunctionRef<bool(int, Part *_Nonnull, uint64_t)> call, int number,
    uint64_t n) {
  // At the same address each time.
  static std::array<Part, 2> parts;
  uint64_t value = 0;
  for (Part &part : parts) {
    part.kept = nullptr;
    for (uint64_t &place : part.places) place = ++value;
  }
  parts.front().next = &parts.back();
  parts.back().next = &parts.front();
  Used().clear();
  if (!call(number, &parts.front(), n)) return {};
  std::vector<uint64_t> left = Used();
  for (const Part &part : parts) {
    left.push_back(Number(part.kept));
    for (uint64_t place : part.places) left.push_back(place);
  }
  return left;
}

TEST(RandomFunctionsTest, DoTheSame) {
  constexpr int kRuns = 32;
  constexpr int kAtLeast = 100;
  // The same in each run on purpose, and nothing secret comes of it.
  // NOLINTNEXTLINE(bugprone-random-generator-seed,cert-msc32-c,cert-msc51-cpp)
  std::mt19937_64 random;
  int number = 0;
  for (; !Left(CallPlain, number, 0).empty(); ++number) {
    for (int run = 0; run < kRuns; ++run) {
      uint64_t n = random();
      ASSERT_EQ(Left(CallPlain, number, n), Left(CallSunk, number, n))
          << "function " << number << " of " << n;
    }
  }
  EXPECT_GE(number, kAtLeast);
}

}  // namespace

void Use(uint64_t *_Nonnull place) {
  Used().push_back(Number(place));
  *place += Used().size();
}

}  // namespace bedrock
