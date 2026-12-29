// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, and none tried: what is read and written is text of any length.
#include "bedrock/testonly/instruction_pins.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/container/btree_map.h"
#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_replace.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::StatusIs;
using ::testing::AllOf;
using ::testing::ElementsAre;
using ::testing::EndsWith;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::Pair;
using ::testing::SizeIs;

// A pin, and the counts around it that the policy (1%) separates.
constexpr uint64_t kPinned = 10000;
constexpr uint64_t kPercentBase = 100;
constexpr uint64_t kOnePercent =
    kPinned * kInstructionPolicyPercent / kPercentBase;
constexpr uint64_t kAtTheLimitAbove = kPinned + kOnePercent;
constexpr uint64_t kPastTheLimitAbove = kAtTheLimitAbove + 1;
constexpr uint64_t kAtTheLimitBelow = kPinned - kOnePercent;
constexpr uint64_t kPastTheLimitBelow = kAtTheLimitBelow - 1;

// Counts of functions in a profile.
constexpr uint64_t kBusy = 600;
constexpr uint64_t kQuiet = 400;
constexpr uint64_t kMoved = 5000;
constexpr uint64_t kMovedTo = 5600;
constexpr uint64_t kSmall = 100;
// The functions of a profile that has more than the pins keep.
constexpr uint64_t kManyFunctions = 30;

// A dump as callgrind writes it with --compress-strings=no --compress-pos=no:
// `ServeMessage` runs 40 instructions of its own and calls `walk` (60
// inclusive); `loop` is the test's own code (7), which calls `ServeMessage`
// (100 inclusive, as the line after `calls=` says).
constexpr std::string_view kDump = R"(# callgrind format
version: 1
creator: callgrind-3.27.1
desc: Trigger: Client Request: getattr
events: Ir
totals: 107

ob=/test/run
fl=/x/serve.cc
fn=program::Loop::ServeMessage(std::span<char const>)
10 40
cfn=walk()
calls=2 0
11 60

fl=/x/walk.cc
fn=walk()
5 60

fl=/x/test.cc
fn=Test::loop()
20 7
cfn=program::Loop::ServeMessage(std::span<char const>)
calls=1 0
21 100
)";
constexpr uint64_t kDumpTotal = 107;
constexpr uint64_t kDumpServed = 100;
constexpr uint64_t kDumpWalk = 60;
constexpr uint64_t kDumpLoop = 7;
constexpr uint64_t kDumpServeSelf = 40;

constexpr std::string_view kLoopEntry = "program::Loop::ServeMessage(";

// ServeMessage gets memory three times: twice from malloc through operator new,
// and once from realloc, which calls malloc itself.
constexpr std::string_view kDumpWithMalloc =
    R"(desc: Trigger: Client Request: getattr
events: Ir
totals: 127

fn=Test::loop()
20 7
cfn=program::Loop::ServeMessage(std::span<char const>)
calls=1 0
21 120

fn=program::Loop::ServeMessage(std::span<char const>)
10 40
cfn=operator new(unsigned long)
calls=2 0
11 40
cfn=realloc
calls=1 0
12 20
cfn=posix_memalign
calls=5 0
12 20

fn=operator new(unsigned long)
13 10
cfn=malloc
calls=2 0
14 30

fn=posix_memalign
18 5
cfn=_mid_memalign.isra.0
calls=5 0
18 15

fn=_mid_memalign.isra.0
19 5
cfn=malloc
calls=5 0
19 10

fn=realloc
15 5
cfn=malloc
calls=1 0
16 15

fn=malloc
17 55
)";

// The test's own code, as the guest test names it.
constexpr std::array<std::string_view, 3> kTestOnly = {"__wrap_",
                                                       "Hook::", "testing::"};
constexpr std::array<std::string_view, 1> kTrampolines = {"__wrap_"};
constexpr std::array<std::string_view, 2> kHooks = {"Hook::Known(",
                                                    "Hook::Inner("};

CountedCode Code() {
  return CountedCode{.loop_entry = kLoopEntry,
                     .test_only = kTestOnly,
                     .trampolines = kTrampolines,
                     .hooks = kHooks};
}

// ServeMessage (40 of its own) calls `walk` (60 inclusive) and the
// production `Send` (100 inclusive), which calls the test's hook
// `Hook::Known` (30 inclusive: 20 of its own and 10 in `memcpy`) and `open`
// through the trampoline `__wrap_open` (5 of its own, then `open`: 50
// inclusive). `Hook::Known` is also called through the trampoline.
constexpr std::string_view kDumpWithHooks =
    R"(desc: Trigger: Client Request: create
events: Ir
totals: 197

fn=Test::loop()
20 7
cfn=program::Loop::ServeMessage(std::span<char const>)
calls=1 0
21 220

fn=program::Loop::ServeMessage(std::span<char const>)
10 40
cfn=walk()
calls=2 0
11 60
cfn=Send()
calls=1 0
12 120

fn=walk()
5 60

fn=Send()
6 5
cfn=Hook::Known(int)
calls=1 0
7 30
cfn=__wrap_open
calls=1 0
8 85

fn=Hook::Known(int)
9 20
cfn=memcpy
calls=1 0
10 10

fn=memcpy
11 10

fn=__wrap_open
12 5
cfn=Hook::Known(int)
calls=1 0
13 30
cfn=open
calls=1 0
14 50

fn=open
15 50
)";
constexpr uint64_t kHooksServed = 220;
// 30 (the hook, from Send) + 30 (the hook, from the trampoline) + 5 (the
// trampoline's own instructions).
constexpr uint64_t kHooksTestCode = 65;
constexpr uint64_t kOpenSelf = 50;
// `Hook::Known` (40 inclusive: 10 of its own and `Plain` 30) calls the
// production function `Plain` (30 inclusive: 5 of its own and `Hook::Inner`
// 25), which calls another hook, `Hook::Inner` (25: 15 of its own and the
// trampoline `__wrap_read`, 10 inclusive: 4 of its own, then `read` 6). The
// outer hook's cost holds the inner one and the trampoline: counted once.
constexpr std::string_view kNestedDump =
    R"(desc: Trigger: Client Request: create
events: Ir
totals: 150

fn=Test::loop()
1 0
cfn=program::Loop::ServeMessage(std::span<char const>)
calls=1 0
2 100

fn=program::Loop::ServeMessage(std::span<char const>)
10 20
cfn=Hook::Known(int)
calls=1 0
11 40
cfn=walk()
calls=1 0
12 40

fn=walk()
5 40

fn=Hook::Known(int)
6 10
cfn=Plain()
calls=1 0
7 30

fn=Plain()
8 5
cfn=Hook::Inner()
calls=1 0
9 25

fn=Hook::Inner()
10 15
cfn=__wrap_read
calls=1 0
11 10

fn=__wrap_read
12 4
cfn=read
calls=1 0
13 6

fn=read
14 6
)";
constexpr uint64_t kNestedServed = 100;
// Only the outer hook's 40.
constexpr uint64_t kNestedTestCode = 40;

constexpr std::string_view kSneakyDump =
    R"(desc: Trigger: Client Request: create
events: Ir
totals: 100

fn=Test::loop()
1 0
cfn=program::Loop::ServeMessage(std::span<char const>)
calls=1 0
2 100

fn=program::Loop::ServeMessage(std::span<char const>)
10 4
cfn=Hook::Sneaky()
calls=1 0
11 96

fn=Hook::Sneaky()
12 96
)";

OperationProfile Profile(const std::string &name, uint64_t served,
                         const absl::btree_map<std::string, uint64_t> &self) {
  return OperationProfile{.name = name,
                          .served = served,
                          .total = served,
                          .self = self,
                          .unexpected = {}};
}

TEST(InstructionPinsTest, ADumpGivesTheLoopsInclusiveCostAndEachFunctionsOwn) {
  ASSERT_OK_AND_ASSIGN(OperationProfile profile,
                       ParseCallgrindDump(kDump, Code()));
  EXPECT_EQ(profile.name, "getattr");
  EXPECT_EQ(profile.total, kDumpTotal);
  EXPECT_EQ(profile.served, kDumpServed);
  EXPECT_EQ(profile.self.at("walk()"), kDumpWalk);
  EXPECT_EQ(profile.self.at("Test::loop()"), kDumpLoop);
  EXPECT_EQ(
      profile.self.at("program::Loop::ServeMessage(std::span<char const>)"),
      kDumpServeSelf);
}

TEST(InstructionPinsTest, ADumpWithNoTriggerIsRefused) {
  EXPECT_THAT(ParseCallgrindDump("totals: 5\n", Code()),
              StatusIs(absl::StatusCode::kInvalidArgument));
}

// Else a wrong name of the entry counts nothing, and that would hold for ever.
TEST(InstructionPinsTest, ADumpThatNeverCallsTheEntryIsRefused) {
  CountedCode code = Code();
  code.loop_entry = "Renamed(";
  EXPECT_THAT(ParseCallgrindDump(kDump, code),
              StatusIs(absl::StatusCode::kInvalidArgument,
                       HasSubstr("nothing calls Renamed(")));
}

TEST(InstructionPinsTest, HowToCopyTheFileIsSaidOfAnyPackage) {
  constexpr std::string_view kOutputs = "/a/bazel-out/k8-opt/testlogs/t";
  EXPECT_THAT(HowToCopy(kOutputs, "pins.txt"),
              HasSubstr("cp bazel-out/k8-opt/testlogs/t/pins.txt pins.txt\n"));
  EXPECT_THAT(
      HowToCopy(kOutputs, "a/b/pins.txt"),
      HasSubstr("cp bazel-out/k8-opt/testlogs/t/pins.txt a/b/pins.txt\n"));
}

TEST(InstructionPinsTest, TheTestsOwnHooksAndTrampolinesAreNotCounted) {
  ASSERT_OK_AND_ASSIGN(OperationProfile profile,
                       ParseCallgrindDump(kDumpWithHooks, Code()));
  EXPECT_EQ(profile.test_code, kHooksTestCode);
  EXPECT_EQ(profile.served, kHooksServed - kHooksTestCode);
  EXPECT_THAT(profile.unexpected, IsEmpty());
  // The test's own functions are not in the profile of what moved.
  EXPECT_EQ(profile.self.count("Hook::Known(int)"), 0u);
  EXPECT_EQ(profile.self.count("__wrap_open"), 0u);
  EXPECT_EQ(profile.self.at("open"), kOpenSelf);
}

TEST(InstructionPinsTest, EditingAHookDoesNotMoveTheCount) {
  // The hook of kDumpWithHooks with 100 more instructions of its own, both
  // times the loop calls it: the same count.
  std::string heavier =
      absl::StrReplaceAll(kDumpWithHooks, {{"9 20\n", "9 120\n"},
                                           {"7 30\n", "7 130\n"},
                                           {"13 30\n", "13 130\n"},
                                           {"21 220\n", "21 420\n"},
                                           {"12 120\n", "12 320\n"},
                                           {"8 85\n", "8 185\n"}});
  ASSERT_OK_AND_ASSIGN(OperationProfile before,
                       ParseCallgrindDump(kDumpWithHooks, Code()));
  ASSERT_OK_AND_ASSIGN(OperationProfile after,
                       ParseCallgrindDump(heavier, Code()));
  EXPECT_EQ(after.served, before.served);
}

TEST(InstructionPinsTest,
     TestCodeBelowAHookThroughAPlainFunctionIsCountedOnce) {
  ASSERT_OK_AND_ASSIGN(OperationProfile profile,
                       ParseCallgrindDump(kNestedDump, Code()));
  EXPECT_EQ(profile.test_code, kNestedTestCode);
  EXPECT_EQ(profile.served, kNestedServed - kNestedTestCode);
  EXPECT_THAT(profile.unexpected, IsEmpty());
}

TEST(InstructionPinsTest, ATestFunctionThatIsNoKnownHookIsNamed) {
  ASSERT_OK_AND_ASSIGN(OperationProfile profile,
                       ParseCallgrindDump(kSneakyDump, Code()));
  EXPECT_THAT(profile.unexpected, ElementsAre("Hook::Sneaky()"));
}

TEST(InstructionPinsTest, PinsRoundTrip) {
  constexpr std::array<std::string_view, 2> kOrder = {"getattr", "create"};
  absl::btree_map<std::string, OperationProfile> measured;
  measured["getattr"] =
      Profile("getattr", kPinned, {{"a()", kBusy}, {"b()", kQuiet}});
  measured["create"] = Profile("create", kMoved, {{"c()", kMoved}});
  std::string text = RenderPins("# header\n", kOrder, {}, measured);
  ASSERT_OK_AND_ASSIGN(auto pins, ParsePins(text));
  ASSERT_THAT(pins, SizeIs(kOrder.size()));
  EXPECT_EQ(pins.at("getattr").served, kPinned);
  ASSERT_THAT(pins.at("getattr").top, SizeIs(kOrder.size()));
  EXPECT_EQ(pins.at("getattr").top[0].first, "a()");
  EXPECT_EQ(pins.at("create").served, kMoved);
  EXPECT_THAT(ComparePins(pins, measured), IsEmpty());
}

// Else a change would move the rows of operations that it hardly touches.
TEST(InstructionPinsTest, AnOperationThatHoldsKeepsItsRows) {
  constexpr std::array<std::string_view, 2> kOrder = {"held", "moved"};
  absl::btree_map<std::string, Pin> pins;
  pins["held"] = Pin{.served = kPinned, .top = {{"a()", kQuiet}}};
  pins["moved"] = Pin{.served = kPinned, .top = {{"a()", kQuiet}}};
  absl::btree_map<std::string, OperationProfile> measured;
  measured["held"] = Profile("held", kAtTheLimitBelow, {{"b()", kBusy}});
  measured["moved"] = Profile("moved", kPastTheLimitBelow, {{"b()", kBusy}});
  EXPECT_EQ(RenderPins("", kOrder, pins, measured),
            absl::StrCat("op/held ", kPinned, "\n",              //
                         "op/moved ", kPastTheLimitBelow, "\n",  //
                         "fn/held\t", kQuiet, "\ta()\n",         //
                         "fn/moved\t", kBusy, "\tb()\n"));
}

TEST(InstructionPinsTest, AFileWithABadLineIsRefused) {
  EXPECT_THAT(ParsePins("op/getattr many\n"),
              StatusIs(absl::StatusCode::kInvalidArgument));
}

TEST(InstructionPinsTest, TheFunctionsKeptAreTheTwentyWithTheMost) {
  constexpr std::array<std::string_view, 1> kOrder = {"x"};
  absl::btree_map<std::string, uint64_t> self;
  for (uint64_t i = 1; i <= kManyFunctions; ++i) {
    self[absl::StrCat("f", i)] = i;
  }
  absl::btree_map<std::string, OperationProfile> measured;
  measured["x"] = Profile("x", kPinned, self);
  std::string text = RenderPins("", kOrder, {}, measured);
  ASSERT_OK_AND_ASSIGN(auto pins, ParsePins(text));
  ASSERT_THAT(pins.at("x").top, SizeIs(kPinnedFunctionCount));
  EXPECT_EQ(pins.at("x").top.front().first, "f30");
  EXPECT_EQ(pins.at("x").top.back().first, "f11");
}

// Two names that agree up to the cut are two rows, each with its own count.
TEST(InstructionPinsTest, ALongNameIsCutInItsRow) {
  constexpr std::array<std::string_view, 1> kOrder = {"x"};
  std::string whole(kPinnedNameBytes, 'w');
  std::string prefix(kPinnedNameBytes, 'v');
  absl::btree_map<std::string, OperationProfile> measured;
  measured["x"] = Profile("x", kPinned,
                          {{absl::StrCat(prefix, "::One"), kBusy},
                           {absl::StrCat(prefix, "::Two"), kQuiet},
                           {whole, kSmall}});
  std::string cut = absl::StrCat(prefix, "...");
  EXPECT_EQ(RenderPins("", kOrder, {}, measured),
            absl::StrCat("op/x ", kPinned, "\n",             //
                         "fn/x\t", kBusy, "\t", cut, "\n",   //
                         "fn/x\t", kQuiet, "\t", cut, "\n",  //
                         "fn/x\t", kSmall, "\t", whole, "\n"));
}

// A report compares such rows one by one, the most instructions first: here
// the first moved, and the second did not.
TEST(InstructionPinsTest, RowsOfOneCutNameAreComparedEachWithItsOwn) {
  std::string prefix(kPinnedNameBytes, 'v');
  std::string cut = absl::StrCat(prefix, "...");
  absl::btree_map<std::string, Pin> pins;
  pins["x"] = Pin{.served = kPinned, .top = {{cut, kMoved}, {cut, kQuiet}}};
  absl::btree_map<std::string, OperationProfile> measured;
  measured["x"] = Profile("x", kPastTheLimitAbove,
                          {{absl::StrCat(prefix, "::One"), kMovedTo},
                           {absl::StrCat(prefix, "::Two"), kQuiet}});
  std::vector<std::string> failures = ComparePins(pins, measured);
  ASSERT_THAT(failures, SizeIs(1));
  EXPECT_THAT(failures[0], EndsWith(absl::StrCat("\n    +", kBusy, "  ", cut)));
  EXPECT_EQ(absl::c_count(failures[0], '\n'), 1) << failures[0];
}

TEST(InstructionPinsTest, WithinOnePercentHoldsEitherWay) {
  absl::btree_map<std::string, Pin> pins{{"getattr", Pin{.served = kPinned}}};
  absl::btree_map<std::string, OperationProfile> measured;
  measured["getattr"] = Profile("getattr", kAtTheLimitAbove, {});
  EXPECT_THAT(ComparePins(pins, measured), IsEmpty());
  measured["getattr"] = Profile("getattr", kAtTheLimitBelow, {});
  EXPECT_THAT(ComparePins(pins, measured), IsEmpty());
}

TEST(InstructionPinsTest,
     AboveOnePercentFailsNamingTheOperationAndTheFunctionThatMoved) {
  absl::btree_map<std::string, Pin> pins;
  pins["getattr"] =
      Pin{.served = kPinned, .top = {{"walk()", kMoved}, {"x()", kSmall}}};
  pins["create"] = Pin{.served = kPinned, .top = {}};
  absl::btree_map<std::string, OperationProfile> measured;
  measured["getattr"] = Profile("getattr", kPastTheLimitAbove,
                                {{"walk()", kMovedTo}, {"x()", kSmall}});
  measured["create"] = Profile("create", kPinned, {});
  std::vector<std::string> failures = ComparePins(pins, measured);
  ASSERT_THAT(failures, SizeIs(1));
  EXPECT_THAT(failures[0],
              HasSubstr(absl::StrCat("getattr: ", kPastTheLimitAbove)));
  EXPECT_THAT(failures[0], HasSubstr("above"));
  EXPECT_THAT(failures[0],
              HasSubstr("a change that clearly simplifies the code may cost "
                        "up to 2% more per operation"));
  EXPECT_THAT(failures[0], HasSubstr(absl::StrCat("+", kBusy, "  walk()")));
  EXPECT_FALSE(absl::StrContains(failures[0], "x()"));
}

TEST(InstructionPinsTest, BelowOnePercentFailsAskingForALowerPin) {
  absl::btree_map<std::string, Pin> pins{{"unlink", Pin{.served = kPinned}}};
  absl::btree_map<std::string, OperationProfile> measured;
  measured["unlink"] = Profile("unlink", kPastTheLimitBelow, {});
  std::vector<std::string> failures = ComparePins(pins, measured);
  ASSERT_THAT(failures, SizeIs(1));
  EXPECT_THAT(failures[0], HasSubstr("below: lower the pin"));
  EXPECT_THAT(failures[0], HasSubstr("-1.01%"));
}

TEST(InstructionPinsTest, AnOperationWithNoPinOrNoMeasurementFails) {
  absl::btree_map<std::string, Pin> pins{{"old", Pin{.served = kSmall}}};
  absl::btree_map<std::string, OperationProfile> measured;
  measured["new"] = Profile("new", kBusy, {});
  std::vector<std::string> failures = ComparePins(pins, measured);
  ASSERT_THAT(failures, SizeIs(2));
  EXPECT_THAT(failures[0],
              HasSubstr(absl::StrCat("new: measured ", kBusy,
                                     " instructions and has no pin")));
  EXPECT_THAT(failures[1],
              HasSubstr(absl::StrCat("old: pinned at ", kSmall,
                                     " instructions and not measured")));
}

// A log as valgrind writes it with --trace-syscalls=yes: a read by one thread
// ends after another has started a write, a child of fork(2) closes a file, and
// the first call of a new thread is on the line of the clone(2) that made it.
constexpr std::string_view kLog =
    R"(==7== Callgrind, a call-graph generating cache profiler
SYSCALL[7,1](  0) sys_read ( 3, 0x1ffe, 1 ) --> [async] ... 
SYSCALL[7,2](  1) sys_write ( 4, 0x1ffe, 1 )[sync] --> Success(0x1) 
SYSCALL[7,1](  0) ... [async] --> Success(0x1) 
SYSCALL[7,1](228) sys_clock_gettime( 1, 0x1ffe )[sync] --> Success(0x0) 
SYSCALL[8,1](  3) sys_close ( 3 )[sync] --> Success(0x0) 
SYSCALL[7,1](  0) sys_read ( 3, 0x1ffe, 1 )[sync] --> Failure(0x5) 
SYSCALL[7,1](72) sys_fcntl[ARG3=='lock'] ( 3, 6, 0x1ffeffe8f0 )[sync] --> Success(0x0)
SYSCALL[7,1](56) sys_clone ( 3d0f00 ) --> [pre-success] Success(0x9) SYSCALL[7,3](273) sys_set_robust_list ( 0x69 )[sync] --> Success(0x0)
SYSCALL[7,1](12) sys_brk ( 0x4a2b000 ) --> [pre-success] Success(0x4a2b000)
SYSCALL[7,1](229) sys_clock_getres( 1, 0x1ffe )[sync] --> Success(0x0)
==7== I   refs:      146,836
)";

TEST(InstructionPinsTest, EachBlockFromTheHeapCountsOnce) {
  ASSERT_OK_AND_ASSIGN(OperationProfile profile,
                       ParseCallgrindDump(kDumpWithMalloc, Code()));
  EXPECT_EQ(profile.allocations, 8);
  ASSERT_OK_AND_ASSIGN(profile, ParseCallgrindDump(kDump, Code()));
  EXPECT_EQ(profile.allocations, 0);
}

TEST(InstructionPinsTest, EachSystemCallOfTheLogCountsOnce) {
  EXPECT_THAT(SystemCallsInLog(kLog),
              ElementsAre(Pair("clone", 1), Pair("close", 1), Pair("fcntl", 1),
                          Pair("read", 2), Pair("set_robust_list", 1),
                          Pair("write", 1)));
}

TEST(InstructionPinsTest, ASystemCallMoreOrFewerFails) {
  absl::btree_map<std::string, Pin> pins;
  pins["read"] =
      Pin{.served = kPinned, .exact = {{"close", 1}, {"open", 1}, {"read", 1}}};
  absl::btree_map<std::string, OperationProfile> measured;
  measured["read"] = Profile("read", kPinned, {});
  measured["read"].exact = {{"open", 1}, {"read", 2}, {"stat", 1}};
  EXPECT_THAT(
      ComparePins(pins, measured),
      ElementsAre(
          "read: other calls"
          "\n    close: 0 against the pin of 1, fewer: lower the pin to "
          "keep the gain"
          "\n    read: 2 against the pin of 1, more: explain the rise "
          "or remove it"
          "\n    stat: 1 against the pin of 0, more: explain the rise "
          "or remove it"));
  // The instructions moved too: both are said.
  measured["read"].served = kPastTheLimitAbove;
  std::vector<std::string> failures = ComparePins(pins, measured);
  ASSERT_THAT(failures, SizeIs(1));
  EXPECT_THAT(failures[0], AllOf(HasSubstr("above"), HasSubstr("stat: 1")));
}

TEST(InstructionPinsTest, HeldBytesHaveTheMarginOfInstructions) {
  absl::btree_map<std::string, Pin> pins;
  pins["wait"] =
      Pin{.served = kPinned, .exact = {{std::string(kHeldBytes), kPinned}}};
  absl::btree_map<std::string, OperationProfile> measured;
  measured["wait"] = Profile("wait", kPinned, {});
  uint64_t &held = measured["wait"].exact[kHeldBytes];
  for (uint64_t within : {kPinned, kPinned + 1, kPinned - 1}) {
    held = within;
    EXPECT_THAT(ComparePins(pins, measured), IsEmpty()) << within;
  }
  for (uint64_t outside : {kPastTheLimitAbove, kPastTheLimitBelow}) {
    held = outside;
    EXPECT_THAT(ComparePins(pins, measured), SizeIs(1)) << outside;
  }
}

TEST(InstructionPinsTest, SystemCallsHaveRowsOfTheirOperation) {
  constexpr std::array<std::string_view, 1> kOrder = {"read"};
  absl::btree_map<std::string, OperationProfile> measured;
  measured["read"] = Profile("read", kPinned, {});
  measured["read"].exact = {{"open", 1}, {"read", 2}};
  std::string text = RenderPins("", kOrder, {}, measured);
  EXPECT_EQ(text, absl::StrCat("op/read ", kPinned, "\n",
                               "op/read:open 1\nop/read:read 2\n"));
  ASSERT_OK_AND_ASSIGN(auto pins, ParsePins(text));
  EXPECT_THAT(ComparePins(pins, measured), IsEmpty());
}

}  // namespace
}  // namespace bedrock
