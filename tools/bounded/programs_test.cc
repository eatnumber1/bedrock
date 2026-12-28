// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The two programs that bounded_work_test runs in a build. What the report of
// the example has to say is for //tools/bounded/testonly:example_test.
//
// No proof tried: one of them runs in clang, and the other reads files.
#include <string>
#include <string_view>
#include <vector>

#include "absl/container/flat_hash_map.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/strings/str_split.h"
#include "bedrock/environment.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/whole_file.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::testing::Field;
using ::testing::HasSubstr;
using ::testing::Ne;

class ProgramsTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ASSERT_OK_AND_ASSIGN(environment_, ReadEnvironment());
  }

  std::string Variable(const std::string &name) { return environment_[name]; }

  // What the plugin prints for the module at `path`.
  std::string Work(const std::string &path) {
    std::vector<std::string> argv = {
        Variable("CLANG"),
        absl::StrCat("-fpass-plugin=", Variable("PLUGIN")),
        "-O0",
        "-S",
        "-emit-llvm",
        "-o",
        "/dev/null",
        "-x",
        "ir",
        path};
    absl::StatusOr<ProgramRun> run =
        RunProgram(argv.front(), argv, Capture::kStdout);
    EXPECT_THAT(run, IsOkAndHolds(Field(&ProgramRun::wait_status, 0)));
    return run.value_or(ProgramRun()).output;
  }

  ProgramRun RunBounded(const std::vector<std::string> &arguments) {
    std::vector<std::string> argv = {Variable("BOUNDED")};
    argv.insert(argv.end(), arguments.begin(), arguments.end());
    absl::StatusOr<ProgramRun> run =
        RunProgram(argv.front(), argv, Capture::kOutput);
    EXPECT_THAT(run, IsOk());
    return run.value_or(ProgramRun());
  }

 private:
  absl::flat_hash_map<std::string, std::string> environment_;
};

// What the plugin finds in each function of testonly/calls.ll.
constexpr std::string_view kOfCalls =
    R"(Places call 1 unit.cc:2 elsewhere
Places call 1 unit.cc:5, in line at unit.cc:2 elsewhere
Spins problem loop unit.cc:9
Assembly problem asm (no place)
Makes makes 1 co.cleanup
MakesInAVector makes 1 co.cleanup
Method call 1 (no place) takes
FewerFirst call 1 (no place) takes
FewerLast call 1 (no place) takes
OfAFile problem pointer (no place)
NoMethod problem pointer (no place)
BehindTheTable problem pointer (no place)
DataForAMethod problem pointer (no place)
UnreadTable problem pointer (no place)
TestedLate problem pointer (no place)
OfTheLibrary problem pointer (no place)
OfASharedPointer call 1 (no place) takes
OfAWeakPointer call 1 (no place) takes
EitherResumes problem resume (no place)
EitherResumesOne problem resume (no place)
FramesChosenApart problem pointer (no place)
ResumesOrDestroys problem pointer (no place)
ResumesOrCalls problem pointer (no place)
MergedResumes problem resume (no place)
MergedResumesOne problem resume (no place)
MergedDestroys nothing
FramesMergedApart problem pointer (no place)
AnyFunction problem pointer (no place)
AnotherWord problem pointer (no place)
GivesANumber problem pointer (no place)
)";

TEST_F(ProgramsTest, ReadWhatClangMakesOnlySometimes) {
  std::string found;
  std::string function;
  bool nothing = false;
  std::string work = Work(Variable("CALLS"));
  for (std::string_view line : absl::StrSplit(work, '\n', absl::SkipEmpty())) {
    std::vector<std::string_view> fields = absl::StrSplit(line, '\t');
    if (fields.front() == "file") continue;
    if (fields.front() == "function") {
      if (nothing) absl::StrAppend(&found, function, " nothing\n");
      function = fields.at(1);
      nothing = true;
      continue;
    }
    absl::StrAppend(&found, function, " ", absl::StrJoin(fields, " "), "\n");
    nothing = false;
  }
  EXPECT_EQ(found, kOfCalls);
}

// That a plugin and a program of a coverage or debug build give the same. Both
// are made from one source, so what the report says is not judged here.
TEST_F(ProgramsTest, ReportWhatTheBuildReports) {
  std::string work = absl::StrCat(::testing::TempDir(), "/work.txt");
  ASSERT_THAT(WriteStringToFile(work, Work(Variable("BITCODE"))), IsOk());
  ASSERT_OK_AND_ASSIGN(std::string report,
                       ReadFileToString(Variable("REPORT")));
  ProgramRun bounded = RunBounded({work, "10000000", Variable("WORK")});
  EXPECT_EQ(bounded.wait_status, 0);
  EXPECT_EQ(bounded.output, report);
}

TEST_F(ProgramsTest, SayWhatIsWrongWithTheArguments) {
  std::string work = Variable("WORK");
  EXPECT_THAT(RunBounded({}).output, HasSubstr("usage: "));
  EXPECT_THAT(RunBounded({work, "many"}).output, HasSubstr("usage: "));
  // It is a list, and says nothing of any function's work.
  EXPECT_THAT(RunBounded({work, "1"}).wait_status, Ne(0));
  EXPECT_THAT(RunBounded({"/none", "1"}).output, HasSubstr("/none"));
  EXPECT_THAT(RunBounded({work, "1", "/none"}).output, HasSubstr("/none"));
  // A directory opens, and can't be read.
  EXPECT_THAT(RunBounded({"/", "1"}).wait_status, Ne(0));
  EXPECT_THAT(RunBounded({work, "1", "/"}).wait_status, Ne(0));
  EXPECT_THAT(RunBounded({work, "1", Variable("REPORT")}).wait_status, Ne(0));
}

}  // namespace
}  // namespace bedrock
