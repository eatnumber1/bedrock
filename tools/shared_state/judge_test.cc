// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, and none tried: the facts are examples of what the plugin writes.
#include "tools/shared_state/judge.h"

#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_replace.h"
#include "absl/strings/str_split.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/case_name.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "tools/shared_state/facts.h"

namespace bedrock {
namespace {

using ::absl_testing::StatusIs;
using ::testing::ElementsAreArray;
using ::testing::HasSubstr;

// main calls start and then serve, which calls handle, and there is a Root.
constexpr std::string_view kProgram =
    "calls main start;calls main serve;calls serve handle;"
    "defined handle Handle;defined main main;defined serve Serve;"
    "defined start Start;record Root struct;record Part struct;"
    "record Both union";

// The facts of `text`, in which a blank stands for a tab and `;` for a new
// line.
FactLines FactsOf(std::string_view text) {
  FactLines facts;
  for (std::string_view line : absl::StrSplit(text, ';', absl::SkipEmpty())) {
    facts.insert(absl::StrReplaceAll(line, {{" ", "\t"}}));
  }
  return facts;
}

struct RefusedCase {
  std::string_view name;
  std::string_view more;  // facts
  ServingProgram program;
  absl::StatusCode code;
  std::string_view message;
};

class RefusedProgramTest : public testing::TestWithParam<RefusedCase> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(RefusedProgramTest, Refused) {
  EXPECT_THAT(Judge(FactsOf(absl::StrCat(kProgram, ";", GetParam().more)),
                    GetParam().program),
              StatusIs(GetParam().code, HasSubstr(GetParam().message)));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Each, RefusedProgramTest,
    testing::Values(RefusedCase{"NothingServes",
                                "",
                                {.serving = "Run", .roots = {"Root"}},
                                absl::StatusCode::kFailedPrecondition,
                                "never call Run"},
                    RefusedCase{"MainIsCalled",
                                "any-time handle;calls handle main",
                                {.serving = "Serve", .roots = {"Root"}},
                                absl::StatusCode::kFailedPrecondition,
                                "never call Serve"},
                    RefusedCase{"NoSuchRoot",
                                "",
                                {.serving = "Serve", .roots = {"Rot"}},
                                absl::StatusCode::kNotFound,
                                "root type Rot"},
                    RefusedCase{"ALockThatGuardsNothing",
                                "guard Root::a Role",
                                {.serving = "Serve",
                                 .roots = {"Root"},
                                 .locks = {"Role", "Mutex"}},
                                absl::StatusCode::kFailedPrecondition,
                                "no GUARDED_BY of the program needs Mutex"},
                    RefusedCase{"NoRoot",
                                "",
                                {.serving = "Serve", .roots = {}},
                                absl::StatusCode::kInvalidArgument,
                                "no root"},
                    RefusedCase{"NoFact",
                                "wrote handle Root::a",
                                {.serving = "Serve", .roots = {"Root"}},
                                absl::StatusCode::kInvalidArgument,
                                "no fact"}),
    CaseName());

struct JudgedCase {
  std::string_view name;
  std::string_view more;  // facts
  std::vector<std::string_view> rows;
};

class JudgeTest : public testing::TestWithParam<JudgedCase> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(JudgeTest, Finds) {
  ASSERT_OK_AND_ASSIGN(
      std::vector<SharedFinding> findings,
      Judge(FactsOf(absl::StrCat(kProgram, ";guard nowhere Mutex;",
                                 GetParam().more)),
            {.serving = "Serve", .roots = {"Root"}, .locks = {"Mutex"}}));
  std::vector<std::string> rows;
  rows.reserve(findings.size());
  for (const SharedFinding &finding : findings) {
    rows.push_back(absl::StrCat(finding.name, "|", finding.kind));
  }
  EXPECT_THAT(rows, ElementsAreArray(GetParam().rows));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Each, JudgeTest,
    testing::Values(
        JudgedCase{"WrittenWhileServing",
                   "field Root::a mutable unguarded unguarded value p;"
                   "writes handle Root::a;writes serve Root::a",
                   {"Root::a|written"}},
        JudgedCase{"WrittenAtTheStart",
                   "field Root::a plain unguarded unguarded value p;"
                   "writes start Root::a",
                   {}},
        JudgedCase{"WrittenByAFunctionWhoseAddressIsTaken",
                   "field Root::a plain unguarded unguarded value p;"
                   "writes start Root::a;"
                   "names handle start",
                   {"Root::a|written"}},
        JudgedCase{"WrittenByAFunctionThatNoneCalls",
                   "field Root::a plain unguarded unguarded value p;"
                   "writes f Root::a;"
                   "defined f F",
                   {"Root::a|written"}},
        JudgedCase{"WrittenAtTheStartByACaller",
                   "field Root::a plain unguarded unguarded value p;"
                   "writes f Root::a;"
                   "defined f F;"
                   "calls start f;"
                   "calls f serve",
                   {}},
        JudgedCase{"Const",
                   "field Root::a const unguarded unguarded value p;"
                   "writes handle Root::a",
                   {}},
        JudgedCase{
            "MutableInAConst",
            "field Root::b const unguarded unguarded opened p value Part;"
            "field Part::c mutable unguarded unguarded value p;"
            "writes handle Part::c",
            {"Part::c|written"}},
        JudgedCase{
            "PartOfAConst",
            "field Root::b const unguarded unguarded opened p value Part;"
            "field Part::c plain unguarded unguarded value p;"
            "field Part::d const unguarded unguarded value p;"
            "writes handle Part::c;writes handle Part::d",
            {}},
        JudgedCase{
            "PartBehindAConst",
            "field Root::b const unguarded unguarded value p pointee Part;"
            "field Part::c plain unguarded unguarded value p;"
            "writes handle Part::c",
            {"Part::c|written"}},
        JudgedCase{"Guarded",
                   "field Root::a plain guarded unguarded value p;"
                   "writes handle Root::a",
                   {"Root::a|guarded"}},
        JudgedCase{"GuardedByNoLock",
                   "field Root::a plain misguarded unguarded value p",
                   {"Root::a|guard"}},
        JudgedCase{"GuardedByALockOfTheProject",
                   "field Root::a plain misguarded unguarded value p;"
                   "guard Root::a Mutex;writes handle Root::a;"
                   "unchecked handle Root::a",
                   {"Root::a|guarded", "Root::a|unchecked"}},
        JudgedCase{"PointeeGuardedByALockOfTheProject",
                   "field Root::b const unguarded misguarded value p "
                   "pointee Part;guard Root::b Mutex;"
                   "field Part::c plain unguarded unguarded value p;"
                   "writes handle Part::c",
                   {"Part::c|guarded"}},
        JudgedCase{"AVariableGuardedByALockOfTheProject",
                   "variable a plain misguarded unguarded value p;"
                   "guard a Mutex;writes handle a",
                   {"a|guarded"}},
        JudgedCase{"GuardedByALockAndByWhatIsNone",
                   "field Root::a plain misguarded unguarded value p;"
                   "guard Root::a Mutex;guard Root::a Role",
                   {"Root::a|guard"}},
        JudgedCase{"ALockOfTheProject",
                   "record Mutex struct;base Mutex value Part;"
                   "field Root::a plain unguarded unguarded opened p value "
                   "Mutex;"
                   "field Mutex::b plain unguarded unguarded value p;"
                   "field Part::c plain unguarded unguarded value p;"
                   "writes handle Mutex::b;writes handle Part::c",
                   {}},
        JudgedCase{"PointeeGuardedByNoLock",
                   "field Root::a plain unguarded misguarded value p",
                   {"Root::a|guard"}},
        JudgedCase{"GuardedButNotChecked",
                   "field Root::a plain guarded unguarded value p;"
                   "unchecked handle Root::a",
                   {"Root::a|unchecked"}},
        JudgedCase{"PartOfAGuarded",
                   "field Root::b plain guarded unguarded opened p value Part;"
                   "field Part::c plain unguarded unguarded value p;"
                   "writes handle Part::c",
                   {"Part::c|guarded"}},
        JudgedCase{"PartBehindAGuardedPointer",
                   "field Root::b const unguarded guarded value p pointee Part;"
                   "field Part::c plain unguarded unguarded value p;"
                   "writes handle Part::c",
                   {"Part::c|guarded"}},
        JudgedCase{"PartBehindAPointerThatAloneIsGuarded",
                   "field Root::b plain guarded unguarded value p pointee Part;"
                   "field Part::c plain unguarded unguarded value p;"
                   "writes handle Part::c",
                   {"Part::c|written"}},
        JudgedCase{"Atomic",
                   "field Root::a plain unguarded unguarded atomic p;"
                   "writes handle Root::a",
                   {"Root::a|atomic"}},
        JudgedCase{"Lock",
                   "field Root::a plain unguarded unguarded lock p;"
                   "writes handle Root::a",
                   {}},
        JudgedCase{"InABase",
                   "base Root value Part;"
                   "field Part::c plain unguarded unguarded value p;"
                   "writes handle Part::c",
                   {"Part::c|written"}},
        JudgedCase{
            "InADerivedClass",
            "field Root::b const unguarded unguarded value p pointee Root;"
            "base Mid value Root;base Part value Root;base Part value Mid;"
            "record Mid struct;"
            "field Part::c plain unguarded unguarded value p;"
            "writes handle Part::c",
            {"Part::c|written"}},
        JudgedCase{"OfNoRoot",
                   "field Part::c plain unguarded unguarded value p;"
                   "writes handle Part::c",
                   {}},
        JudgedCase{"APointerWithoutFields",
                   "field Root::a const unguarded unguarded value p is pointer",
                   {"Root::a|pointer"}},
        JudgedCase{"APointerWithoutFieldsGuarded",
                   "field Root::a const unguarded guarded value p is pointer",
                   {"Root::a|guarded"}},
        JudgedCase{
            "AConstexprPointer",
            "field Root::a constexpr unguarded unguarded value p is pointer",
            {}},
        JudgedCase{
            "ACallable",
            "field Root::a const unguarded unguarded value p is callable",
            {"Root::a|callable"}},
        // A row of the one is none of the other.
        JudgedCase{
            "TwoFieldsOfATypeThatNoFileDefines",
            "field Root::a const unguarded unguarded value p pointee Hidden;"
            "field Root::b plain unguarded unguarded value p pointee Hidden",
            {"Root::a|opaque", "Root::b|opaque"}},
        JudgedCase{
            "TwoFieldsOfAUnion",
            "field Root::a const unguarded unguarded opened p value Both;"
            "field Root::b const unguarded unguarded opened p value Both",
            {"Root::a|union", "Root::b|union"}},
        JudgedCase{"AThreadsVariable",
                   "variable t thread_local unguarded unguarded value p",
                   {"t|thread_local"}},
        JudgedCase{"ACastThatRuns", "unconst handle int", {"Handle|cast"}},
        JudgedCase{"ACastThatRunsByItsAddress",
                   "unconst f int;"
                   "defined f F;"
                   "names start f",
                   {"F|cast"}},
        JudgedCase{"ACastThatRunsAtAnyTime",
                   "unconst f int;"
                   "defined f F;"
                   "any-time f",
                   {"F|cast"}},
        JudgedCase{"ACastInMain", "unconst main int", {"main|cast"}},
        JudgedCase{"ACastInNoFunctionOfAFile",
                   "unconst nowhere int",
                   {"nowhere|cast"}},
        JudgedCase{"ACastThatNoneRuns",
                   "unconst f int;"
                   "defined f F",
                   {}}),
    CaseName());

}  // namespace
}  // namespace bedrock
