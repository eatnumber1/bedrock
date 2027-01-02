// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Whether what a guest sees of two requests comes to the test on the host with
// its names. What is seen and named is //bedrock:shared_memory_test's.
#include <atomic>
#include <cstdint>
#include <memory>
#include <string_view>

#include "absl/functional/any_invocable.h"
#include "bedrock/testonly/shared_memory.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

struct Counters {
  std::atomic<uint64_t> written;
  std::atomic<uint64_t> read;
};

void Share(std::string_view pair) {
  auto counters = std::make_unique<Counters>();
  AnswerInTurn([&](int thread) -> absl::AnyInvocable<void()> {
    // chosen: enough for a request.
    constexpr int kTimes = 200;
    if (pair == "write+read" && thread == 1) {
      return [&] {
        for (int i = 0; i < kTimes; ++i) counters->read += counters->written;
      };
    }
    return [&] {
      for (int i = 0; i < kTimes; ++i) ++counters->written;
    };
  });
}

// No proof: tried none. What is claimed is of two programs, one of which runs
// in a guest under valgrind, and no prover here runs either.
TEST(SharedMemoryGuest, PrintsWhatIsShared) { PrintSharedMemory(Share); }

}  // namespace
}  // namespace bedrock
