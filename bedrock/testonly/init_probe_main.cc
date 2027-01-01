// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Calls bedrock::Init and then does what its argument says, for init_test.cc:
//   N            raises signal N
//   stack        uses its stack up
//   two          raises SIGSEGV in two threads at once
//   termination  has TerminationSignals take SIGTERM
// It exits with 0 if it comes through that.

// The SIG* names: include-cleaner looks for them in <signal.h>, not
// <csignal>.
// NOLINTNEXTLINE(modernize-deprecated-headers): the names' header.
#include <signal.h>

#include <array>
#include <cstddef>
#include <cstdlib>
#include <latch>
#include <span>
#include <string_view>

#include "absl/base/attributes.h"
#include "absl/base/nullability.h"
#include "absl/log/check.h"
#include "absl/status/statusor.h"
#include "absl/strings/numbers.h"
#include "bedrock/init.h"
#include "bedrock/thread.h"

namespace {

constexpr size_t kFrame = 1000;

// Calls itself until the stack is used up.
// NOLINTNEXTLINE(misc-no-recursion): the purpose.
ABSL_ATTRIBUTE_NO_TAIL_CALL int UseStackUp(volatile int &depth) {
  std::array<volatile char, kFrame> frame = {};
  frame[static_cast<size_t>(depth) % kFrame] = 1;
  depth = depth + 1;
  if (depth < 0) return 0;  // never, which the compiler does not know
  return UseStackUp(depth) + frame[0];
}

void FailInTwoThreads() {
  std::latch both(2);
  auto fail = [&] {
    both.arrive_and_wait();
    (void)raise(SIGSEGV);
  };
  absl::StatusOr<bedrock::Thread> other =
      bedrock::Thread::Start({.name = "other"}, fail);
  CHECK_OK(other);
  fail();
}

}  // namespace

int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> arguments = bedrock::Init(argc, argv);
  CHECK_EQ(arguments.size(), 2);
  std::string_view what = arguments[1];
  int signal = 0;
  if (absl::SimpleAtoi(what, &signal)) {
    (void)raise(signal);
    return EXIT_SUCCESS;
  }
  if (what == "stack") {
    volatile int depth = 0;
    return UseStackUp(depth);
  }
  CHECK_EQ(what, "two");
  FailInTwoThreads();
  return EXIT_FAILURE;
}
