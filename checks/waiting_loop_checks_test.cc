// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/waiting_loop_checks.h"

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
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::SizeIs;
using ::testing::StartsWith;

constexpr std::string_view kSleep = "while True:\n    time.sleep(1)\n";
constexpr std::string_view kCount = "while attempts < 3:\n    work()\n";
constexpr std::string_view kShell = "while :; do\n  sleep 1\ndone\n";
constexpr std::string_view kCxx = "while (x) {\n  sleep(1);\n}\n";

std::vector<std::string> LoopsOf(std::string_view path, std::string_view text) {
  return TextsOfRealRules(WaitingLoopsExcused(path, text));
}

TEST(WaitingLoopsExcused, RefusesALoopByItsLine) {
  EXPECT_THAT(LoopsOf("tools/a.py", absl::StrCat("import time\n\n", kSleep)),
              ElementsAre(AllOf(
                  StartsWith("tools/a.py:3: loop sleeps (a timer); fix: "),
                  EndsWith("; see docs/rules/style/no-retry-loops.md"))));
  EXPECT_THAT(LoopsOf("tools/a.py", kCount),
              ElementsAre(HasSubstr("loop counts attempts (a retry budget)")));
  EXPECT_THAT(LoopsOf("tools/a.py", "while tries < 3:\n    sleep(1)\n"),
              ElementsAre(HasSubstr("loop sleeps (a timer) and counts "
                                    "attempts (a retry budget); fix: ")));
}

TEST(WaitingLoopsExcused, ReadsEachLanguage) {
  for (std::string_view path : {"dcfs/a.cc", "tools/a.h", "tools/a.c"}) {
    EXPECT_TRUE(HasKnownLoops(path)) << path;
    EXPECT_THAT(LoopsOf(path, kCxx), SizeIs(1)) << path;
  }
  for (std::string_view path :
       {"tools/a.sh", "tools/a.sh.tpl", "test/qemu/guest/init"}) {
    EXPECT_TRUE(HasKnownLoops(path)) << path;
    EXPECT_THAT(LoopsOf(path, kShell), SizeIs(1)) << path;
  }
  EXPECT_THAT(LoopsOf("tools/a.py", "x = 1\n"), IsEmpty());
  for (std::string_view path : {"docs/a.md", "tools/a.bzl", "tools/a.txt"}) {
    EXPECT_FALSE(HasKnownLoops(path)) << path;
  }
}

TEST(WaitingLoopsExcused, TakesAnExcuseInOrDirectlyAboveTheLoop) {
  for (std::string_view excuse :
       {"unknowable: no event reports it",
        "retry loop approved, russ, 2026-10-23: the kernel asks",
        "cannot signal: a stall is no event"}) {
    for (const std::string &text :
         {absl::StrCat("# Polls.\n# ", excuse, "\n# More.\n", kSleep),
          absl::StrCat("while True:  # ", excuse, "\n    sleep(1)\n"),
          absl::StrCat("while True:\n    # More.\n    f()\n    # ", excuse,
                       "\n    # More.\n    sleep(1)\n    f()\n")}) {
      EXPECT_THAT(LoopsOf("tools/a.py", text), IsEmpty()) << text;
    }
    EXPECT_THAT(LoopsOf("tools/a.sh", absl::StrCat("# ", excuse, "\n", kShell)),
                IsEmpty());
    EXPECT_THAT(LoopsOf("dcfs/a.cc", absl::StrCat("// ", excuse, "\n", kCxx)),
                IsEmpty());
    EXPECT_THAT(
        LoopsOf("dcfs/a.cc", absl::StrCat("/* ", excuse, " */\n", kCxx)),
        IsEmpty());
  }
}

TEST(WaitingLoopsExcused, RefusesAttemptsThatNothingCanSignal) {
  for (std::string_view loop :
       {kCount, std::string_view("while tries < 3:\n    sleep(1)\n")}) {
    EXPECT_THAT(LoopsOf("tools/a.py",
                        absl::StrCat("# cannot signal: no event\n", loop)),
                SizeIs(1))
        << loop;
  }
}

TEST(WaitingLoopsExcused, RefusesACommentThatIsNoExcuse) {
  for (const std::string &text :
       {absl::StrCat("# retry loop approved, russ\n", kSleep),
        absl::StrCat("# unknowable:\n", kSleep),
        absl::StrCat("# cannot signal:\n", kSleep),
        absl::StrCat("# unknowable: x\n\n", kSleep),
        absl::StrCat("# unknowable: x\nx = 1\n", kSleep),
        absl::StrCat("x = 1  # unknowable: x\n", kSleep),
        absl::StrCat(kSleep, "# unknowable: x\n"),
        absl::StrCat("\"unknowable: x\"\n", kSleep),
        absl::StrCat("# polls every second\n", kSleep)}) {
    EXPECT_THAT(LoopsOf("tools/a.py", text), SizeIs(1)) << text;
  }
}

TEST(WaitingLoopsExcused, TakesAnExcuseForItsOwnLoopAlone) {
  EXPECT_THAT(
      LoopsOf("tools/a.py", absl::StrCat("# unknowable: x\n", kSleep, kSleep)),
      ElementsAre(StartsWith("tools/a.py:4: ")));
}

}  // namespace
}  // namespace groundrules
