// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// The programs that crux.bzl's reached_lines and reached_by_any start.
//
// No proof, and none tried: what is tested is what LLVM's own programs make of
// a module, and which of the files there are.
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status_matchers.h"
#include "absl/strings/str_cat.h"
#include "bedrock/environment.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "bedrock/testonly/process.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::testing::HasSubstr;

// How a program ends (DescribeWaitStatus).
constexpr std::string_view kSuccess = "exited with status 0";
constexpr std::string_view kFailure = "exited with status 1";
constexpr std::string_view kMisuse = "exited with status 2";

// main of src/a.cc, whose line 4 returns.
constexpr std::string_view kModule =
    "define i32 @main() !dbg !3 {\n"
    "  ret i32 0, !dbg !5\n"
    "}\n"
    "!llvm.dbg.cu = !{!0}\n"
    "!llvm.module.flags = !{!2}\n"
    "!0 = distinct !DICompileUnit(language: DW_LANG_C_plus_plus_20, file: !1, "
    "emissionKind: LineTablesOnly)\n"
    "!1 = !DIFile(filename: \"src/a.cc\", directory: \"/d\")\n"
    "!2 = !{i32 2, !\"Debug Info Version\", i32 3}\n"
    "!3 = distinct !DISubprogram(name: \"main\", scope: !1, file: !1, line: 3, "
    "type: !4, spFlags: DISPFlagDefinition, unit: !0)\n"
    "!4 = !DISubroutineType(types: !{})\n"
    "!5 = !DILocation(line: 4, column: 1, scope: !3)\n";

class ReachedLinesProgramsTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_OK_AND_ASSIGN(auto environment, ReadEnvironment());
    as_ = environment["LLVM_AS"];
    dis_ = environment["LLVM_DIS"];
    probe_lines_ = environment["PROBE_LINES"];
    report_ = environment["REACHED_LINES_REPORT"];
    any_ = environment["REACHED_BY_ANY"];
  }

  static std::string PathOf(std::string_view name) {
    return absl::StrCat(testing::TempDir(), "/", name);
  }

  static std::string Written(std::string_view name, std::string_view text) {
    std::string path = PathOf(name);
    EXPECT_THAT(WriteStringToFile(path, text), IsOk());
    return path;
  }

  // How `program` ended, whose output is `output_` then.
  std::string Run(const std::string &program, std::vector<std::string> args) {
    args.insert(args.begin(), program);
    ProgramRun run = RunProgram(program, args, Capture::kOutput).value();
    output_ = std::move(run.output);
    return DescribeWaitStatus(run.wait_status);
  }

  // The bitcode of `text`.
  std::string Assembled(std::string_view name, std::string_view text) {
    std::string made = PathOf(absl::StrCat(name, ".bc"));
    std::string source = Written(absl::StrCat(name, ".ll"), text);
    EXPECT_EQ(Run(as_, {source, "-o", made}), kSuccess) << output_;
    return made;
  }

  // How probe_lines ended for `input`.
  std::string Probe(const std::string &as, const std::string &input,
                    const std::string &output) {
    return Run(probe_lines_,
               {absl::StrCat("--as=", as), absl::StrCat("--dis=", dis_),
                "--entry=main", "--files=src/", absl::StrCat("--input=", input),
                absl::StrCat("--lines=", PathOf("lines")),
                absl::StrCat("--output=", output)});
  }

  std::string Report(const std::string &crux, const std::string &lines) {
    return Run(report_,
               {absl::StrCat("--crux=", crux), absl::StrCat("--lines=", lines),
                absl::StrCat("--output=", PathOf("report"))});
  }

  std::string as_;
  std::string dis_;
  std::string probe_lines_;
  std::string report_;
  std::string any_;
  std::string output_;
};

TEST_F(ReachedLinesProgramsTest, LlvmTakesTheModuleWithItsChecks) {
  std::string probed = PathOf("probed.bc");
  ASSERT_EQ(Probe(as_, Assembled("module", kModule), probed), kSuccess)
      << output_;
  EXPECT_THAT(ReadFileToString(PathOf("lines")), IsOkAndHolds("src/a.cc:4"));
  ASSERT_EQ(Run(dis_, {probed, "-o", "-"}), kSuccess) << output_;
  EXPECT_THAT(output_, HasSubstr("store i8 1, ptr @proof_ran_0.flag"));
}

TEST_F(ReachedLinesProgramsTest, AModuleThatCannotBeProbedIsAnError) {
  std::string module = Assembled("module", kModule);
  std::string made = PathOf("made.bc");
  EXPECT_EQ(Run(probe_lines_, {"--none=1"}), kFailure);
  EXPECT_EQ(Probe(as_, PathOf("no-module"), made), kFailure);
  EXPECT_THAT(output_, HasSubstr("no-module"));
  EXPECT_EQ(Probe(as_, Assembled("bare", "@a = global i8 0\n"), made),
            kFailure);
  EXPECT_THAT(output_, HasSubstr("-gline-tables-only"));
  EXPECT_EQ(Probe(as_, module, PathOf("no-directory/made.bc")), kFailure);
  EXPECT_THAT(output_, HasSubstr("no-directory"));
  // It takes no text.
  EXPECT_EQ(Probe(dis_, module, made), kFailure);
  EXPECT_THAT(output_, HasSubstr("llvm-dis exited with status 1"));
}

TEST_F(ReachedLinesProgramsTest, TheReportIsOfWhatCruxSays) {
  std::string crux =
      Written("crux",
              "[Crux] Found counterexample for verification goal\n"
              "[Crux]   proof-ran-1:0:0: error: in main\n"
              "[Crux] Overall status: Invalid.\n");
  std::string lines = Written("two", "src/a.cc:4\nsrc/a.cc:5");
  ASSERT_EQ(Report(crux, lines), kSuccess) << output_;
  EXPECT_THAT(ReadFileToString(PathOf("report")),
              IsOkAndHolds("missed src/a.cc:4\nreached src/a.cc:5\n"));

  EXPECT_EQ(Run(report_, {"--none=1"}), kFailure);
  EXPECT_EQ(Report(PathOf("no-crux"), lines), kFailure);
  EXPECT_THAT(output_, HasSubstr("no-crux"));
  EXPECT_EQ(Report(crux, PathOf("no-lines")), kFailure);
  EXPECT_THAT(output_, HasSubstr("no-lines"));
  EXPECT_EQ(Report(lines, lines), kFailure);
  EXPECT_THAT(output_, HasSubstr("crux-llvm came to no end"));
}

TEST_F(ReachedLinesProgramsTest, TheReportsAreJoined) {
  std::string made = PathOf("any");
  std::string one = Written("one", "reached src/a.cc:4\nmissed src/a.cc:5\n");
  std::string other = Written("other", "reached src/a.cc:5\n");
  ASSERT_EQ(Run(any_, {made, one, other}), kSuccess) << output_;
  EXPECT_THAT(ReadFileToString(made),
              IsOkAndHolds("reached src/a.cc:4\nreached src/a.cc:5\n"));

  EXPECT_EQ(Run(any_, {made, PathOf("no-report")}), kFailure);
  EXPECT_THAT(output_, HasSubstr("no-report"));
  EXPECT_EQ(Run(any_, {}), kMisuse);
  EXPECT_THAT(output_, HasSubstr("usage: "));
}

}  // namespace
}  // namespace bedrock
