// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// A program with lines that a proof runs and lines that it does not
// (reached_lines_test.cc says which, by their numbers).
#include <cstdint>

#include "bedrock/proof/crucible.h"

namespace {

volatile int64_t g_seen = 0;

constexpr int64_t kSmall = 3;  // chosen: any that the limit is above
constexpr int64_t kLimit = 7;  // chosen: any
constexpr int64_t kTwo = 2;    // chosen: any that the limit is above
constexpr int64_t kFour = 4;   // chosen: any that the limit is above
constexpr int64_t kFive = 5;   // chosen: any that the limit is above
constexpr int64_t kNine = 9;   // chosen: any above the limit

// Each place calls another one, so that no two can become one instruction.
[[gnu::noinline]] void Large() { g_seen = kLimit; }
[[gnu::noinline]] void Negative() { g_seen = -1; }
[[gnu::noinline]] void Three() { g_seen = kSmall; }
[[gnu::noinline]] void Five() { g_seen = kFive; }
[[gnu::noinline]] void Nine() { g_seen = kNine; }

[[gnu::always_inline]] inline void SeeLarge() { Large(); }

[[gnu::noinline]] void Sort(int64_t value) {
  if (value > kLimit) SeeLarge();
  if (value < 0) {
    Negative();  // no input that the proof allows
  }
  switch (value) {
    case kSmall:
      Three();
      break;
    case kNine:
      Nine();  // nor here
      break;
    default:
      break;
  }
}

// The proof is of a value that comes back from here.
[[gnu::noinline]] void ComesBack(int64_t value) {
  bedrock::CrucibleAssume(static_cast<uint8_t>(value != kFive),
                          "reached_harness.cc", 0);
}

[[gnu::noinline]] void Two() { g_seen = kTwo; }
[[gnu::noinline]] void Four() { g_seen = kFour; }

// The proof's end of a run that does not come back. (Its symbol is the name
// that reached_lines is given.)
[[gnu::noinline]] void EndOfRun() __asm__("proof_end_of_run");
void EndOfRun() { g_seen = 0; }

}  // namespace

int main() {
  int64_t value = bedrock::CrucibleInt64("value");
  bedrock::CrucibleAssume(static_cast<uint8_t>(value >= 0 && value != kNine),
                          "reached_harness.cc", 0);
  if (value == kFive) Five();
  if (value == kTwo) {
    Two();
    EndOfRun();
    Four();  // what runs only after the end
    bedrock::CrucibleAssume(0, "reached_harness.cc", 0);
  }
  ComesBack(value);
  Sort(value);
  bedrock::CrucibleAssert(static_cast<uint8_t>(value == kSmall), "taken out",
                          0);
  g_seen = value;
  return 0;
}
