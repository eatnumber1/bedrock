// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, and none tried: what is read is found by regular expressions, and
// crux-llvm has no stand-in for RE2.
#include "checks/wait_timeout_checks.h"

#include <string>
#include <string_view>
#include <vector>

#include "absl/strings/str_cat.h"
#include "gmock/gmock.h"
#include "groundrules/refusal_testonly.h"
#include "gtest/gtest.h"

namespace groundrules {
namespace {

using ::testing::AllOf;
using ::testing::ElementsAre;
using ::testing::EndsWith;
using ::testing::IsEmpty;
using ::testing::SizeIs;
using ::testing::StartsWith;

std::vector<std::string> WaitsOf(std::string_view text) {
  return TextsOfRealRules(WaitTimeoutsExplained("a.cc", text));
}

TEST(WaitTimeoutsExplained, RefusesAWaitByItsLine) {
  EXPECT_THAT(WaitsOf("int a;\nint n = ::poll(fds, 2,\n  left_ms);\n"),
              ElementsAre(AllOf(
                  StartsWith("a.cc:2: a timeout can end this poll, and no "
                             "comment says why; fix: "),
                  EndsWith("; see docs/rules/style/no-timers.md"))));
}

TEST(WaitTimeoutsExplained, KnowsTheTimeoutOfEachWait) {
  for (std::string_view call : {
           "poll(fds, n, ms)",
           "syscalls::poll(fd, POLLIN, 1000)",
           "syscalls::poll(entries, absl::Seconds(1))",
           "ppoll(fds, n, &limit, nullptr)",
           "if (a) f(); else poll(fds, n, ms)",
           "poll(fds, n, waited ? 0 : 5)",
           "if (ok && poll(fds, n, ms) > 0) f()",
           "bool b = ok && syscalls::poll(fd, POLLIN, 100).ok()",
           "if (count > poll(fds, n, ms)) f()",
           "int n = a * poll(fds, n, ms)",
           "return ok && poll(fds, n, ms) > 0",
           "epoll_wait(fd, events, n, ms)",
           "epoll_pwait(fd, events, n, ms, nullptr)",
           "epoll_pwait2(fd, events, n, &limit, nullptr)",
           "select(n, &in, nullptr, nullptr, &limit)",
           "pselect(n, &in, nullptr, nullptr, &limit, nullptr)",
           "sigtimedwait(&set, nullptr, &limit)",
           "recvmmsg(fd, messages, n, 0, &limit)",
           "semtimedop(id, ops, n, &limit)",
           "mq_timedsend(q, text, n, 0, &limit)",
           "mq_timedreceive(q, text, n, nullptr, &limit)",
           "io_uring_wait_cqe_timeout(&ring, &cqe, &limit)",
           "io_uring_wait_cqes(&ring, &cqe, 1, &limit, nullptr)",
           "io_uring_submit_and_wait_timeout(&ring, &cqe, 1, &limit, nullptr)",
           "io_uring_prep_timeout(sqe, &limit, 0, 0)",
           "io_uring_prep_link_timeout(sqe, &limit, 0)",
           "mutex_.AwaitWithTimeout(absl::Condition(&f), limit)",
           "ended.WaitForNotificationWithDeadline(end)",
           "changed.WaitWithTimeout(&mutex_, limit)",
           "sqe.opcode = IORING_OP_TIMEOUT",
           "sqe.opcode = IORING_OP_LINK_TIMEOUT",
           "setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof(limit))",
           "Set(SO_SNDTIMEO)",
       }) {
    EXPECT_THAT(WaitsOf(absl::StrCat("  ", call, ";\n")), SizeIs(1)) << call;
  }
}

TEST(WaitTimeoutsExplained, PassesOverWhatEndsAtOnceOrNever) {
  for (std::string_view call : {
           "poll(fds, n, -1)",
           "poll(fds, n, 0)",
           "poll(fds, n, /*timeout_ms=*/-1)",
           "syscalls::poll(fd, POLLIN, waited ? 0 : -1)",
           "syscalls::poll(entries, absl::InfiniteDuration())",
           "syscalls::poll(entries, absl::ZeroDuration())",
           "ppoll(fds, n, nullptr, &mask)",
           "epoll_pwait(fd, events, n, -1, &mask)",
           "select(n, &in, nullptr, nullptr, NULL)",
           "mutex_.AwaitWithTimeout(absl::Condition(&f), absl::ZeroDuration())",
       }) {
    EXPECT_THAT(WaitsOf(absl::StrCat("  ", call, ";\n")), IsEmpty()) << call;
  }
}

TEST(WaitTimeoutsExplained, PassesOverWhatIsNoWait) {
  for (std::string_view text : {
           "int poll(struct pollfd *fds, nfds_t n, int timeout);\n",
           "absl::StatusOr<int> poll(std::span<Entry> fds, Duration left) {\n",
           "bool *AwaitWithTimeout(Condition c, Duration timeout);\n",
           "int __real_poll(struct pollfd *fds, nfds_t n, int timeout);\n",
           "  statement->select(1, 2, 3, 4, five);\n",
           "  statement.select(1, 2, 3, 4, five);\n",
           "  Request<Number> request(ring, poll());\n",
           "  auto poll = 1;\n",
           "  Call(&poll",
           "// poll(fds, n, ms)\n",
           "  Log(\"poll(fds, n, ms)\");\n",
       }) {
    EXPECT_THAT(WaitsOf(text), IsEmpty()) << text;
  }
}

TEST(WaitTimeoutsExplained, TakesAReasonInOrDirectlyAboveTheStatement) {
  for (std::string_view reason :
       {"cannot signal: a stall is no event",
        "unknowable: the device's manual gives none", "The caller's timeout.",
        "It ends at the caller's deadline."}) {
    for (const std::string &text :
         {absl::StrCat("// Waits.\n// ", reason, "\n// More.\n",
                       "int n =\n    poll(fds, n, ms);\n"),
          absl::StrCat("f();\nint n = poll(fds, n, ms);  // ", reason, "\n"),
          absl::StrCat("int n =\n    // ", reason, "\n    poll(fds, n, ms);\n"),
          absl::StrCat("poll(fds, n,  // ", reason, "\n     ms);\n")}) {
      EXPECT_THAT(WaitsOf(text), IsEmpty()) << text;
    }
  }
}

TEST(WaitTimeoutsExplained, RefusesACommentThatIsNoReason) {
  constexpr std::string_view kWait = "poll(fds, n, ms);\n";
  for (const std::string &text :
       {absl::StrCat("// Waits a second.\n", kWait),
        absl::StrCat("// cannot signal:\n", kWait),
        absl::StrCat("// cannot signal: a stall\n\n", kWait),
        absl::StrCat("f();  // cannot signal: a stall\n", kWait),
        absl::StrCat("// cannot signal: a stall\nf();\n", kWait),
        absl::StrCat(kWait, "// cannot signal: a stall\n")}) {
    EXPECT_THAT(WaitsOf(text), SizeIs(1)) << text;
  }
}

TEST(WaitTimeoutsExplained, ReadsEachWaitForItself) {
  EXPECT_THAT(WaitsOf("// cannot signal: a stall\npoll(fds, n, ms);\n"
                      "ppoll(fds, n, &limit, nullptr);\n"),
              ElementsAre(StartsWith("a.cc:3: ")));
}

}  // namespace
}  // namespace groundrules
