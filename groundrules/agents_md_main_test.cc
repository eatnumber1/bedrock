// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The command's exit contract (groundrules/agents_md_main.cc), run with
// files of its own.
#include <sys/wait.h>

#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace groundrules {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::Not;

constexpr char kTool[] = "groundrules/agents_md";
std::string Template() {
  return absl::StrCat(::testing::TempDir(), "_agents.md");
}
std::string Page() { return absl::StrCat(::testing::TempDir(), "AGENTS.md"); }
std::string Built() { return absl::StrCat(::testing::TempDir(), "built.md"); }
std::string Missing() {
  return absl::StrCat(::testing::TempDir(), "no-such-file");
}

// The tool's exit status and what it printed.
struct Result {
  int exit_code;
  std::string output;
};

Result RunTool(const std::vector<std::string> &arguments) {
  std::vector<std::string> argv = {kTool};
  argv.insert(argv.end(), arguments.begin(), arguments.end());
  absl::StatusOr<bedrock::ProgramRun> run =
      bedrock::RunProgram(kTool, argv, bedrock::Capture::kOutput);
  if (!run.ok()) return {.exit_code = -1, .output = run.status().ToString()};
  return {.exit_code = WEXITSTATUS(run->wait_status), .output = run->output};
}

std::string ModuleFile() {
  return absl::StrCat(::testing::TempDir(), "/MODULE.bazel");
}
constexpr char kPinHead[] =
    "git_override(module_name = \"bedrock\", commit = \"";
std::string Commit() { return std::string(40, 'a'); }
std::string OtherCommit() { return std::string(40, 'b'); }

// Makes ROOT/docs/rules/style.
absl::Status MakeDirectories(const std::string &root) {
  std::error_code error;
  std::filesystem::create_directories(absl::StrCat(root, "/docs/rules/style"),
                                      error);
  return error ? absl::InternalError(error.message()) : absl::OkStatus();
}

class AgentsMdMainTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ASSERT_THAT(bedrock::WriteStringToFile(Template(), "# Rules\n"), IsOk());
    ASSERT_THAT(bedrock::WriteStringToFile(Page(), "# Rules\n"), IsOk());
    ASSERT_THAT(bedrock::WriteStringToFile(Built(), "# Rules\n"), IsOk());
  }
};

TEST_F(AgentsMdMainTest, PrintsThePage) {
  Result result = RunTool({Template(), Page()});
  EXPECT_EQ(result.exit_code, 0);
  EXPECT_EQ(result.output, "# Rules\n");
}

TEST_F(AgentsMdMainTest, WritesThePageToTheOutput) {
  const std::string output = absl::StrCat(::testing::TempDir(), "/output.md");
  Result result = RunTool({absl::StrCat("--output=", output), Template()});
  EXPECT_EQ(result.exit_code, 0);
  EXPECT_THAT(result.output, IsEmpty());
  EXPECT_THAT(bedrock::ReadFileToString(output), IsOkAndHolds("# Rules\n"));
}

constexpr std::string_view kRuleText = "---\ntitle: A\n---\n\nCode must run.\n";

TEST_F(AgentsMdMainTest, ASharedRuleLinksToItsHomeAndALocalOneToItsFile) {
  const std::string home = absl::StrCat(::testing::TempDir(), "/home");
  const std::string shared = absl::StrCat(home, "/docs/rules/style/a.md");
  const std::string local = "docs/rules/style/b.md";
  ASSERT_THAT(MakeDirectories(home), IsOk());
  ASSERT_THAT(bedrock::WriteStringToFile(shared, kRuleText), IsOk());
  ASSERT_THAT(MakeDirectories("."), IsOk());
  ASSERT_THAT(bedrock::WriteStringToFile(local, kRuleText), IsOk());
  ASSERT_THAT(
      bedrock::WriteStringToFile(
          Template(), "<!-- rule: style/a -->\n<!-- rule: style/b -->\n"),
      IsOk());
  ASSERT_THAT(bedrock::WriteStringToFile(
                  ModuleFile(), absl::StrCat(kPinHead, Commit(), "\")\n")),
              IsOk());
  Result result = RunTool({"--shared_url=https://x/blob",
                           absl::StrCat("--shared_commit=", Commit()),
                           absl::StrCat("--module_file=", ModuleFile()),
                           Template(), shared, local});
  EXPECT_EQ(result.exit_code, 0);
  EXPECT_EQ(result.output,
            absl::StrCat("- [A](https://x/blob/", Commit(),
                         "/docs/rules/style/a.md):\n  Code must run.\n"
                         "- [A](docs/rules/style/b.md): Code must run.\n"));
}

// The exit code for a page whose shared rules are at `commit`, with
// `module_file` as MODULE.bazel.
int ExitCodeOfPin(const std::string &commit, std::string_view module_file) {
  EXPECT_THAT(bedrock::WriteStringToFile(ModuleFile(), module_file), IsOk());
  Result result = RunTool(
      {"--shared_url=https://x/blob", absl::StrCat("--shared_commit=", commit),
       absl::StrCat("--module_file=", ModuleFile()), Template()});
  if (result.exit_code != 0) {
    EXPECT_THAT(result.output, HasSubstr(absl::StrCat("'", commit,
                                                      "' is not the commit of "
                                                      "bedrock that ",
                                                      ModuleFile(), " pins")));
  }
  return result.exit_code;
}

TEST_F(AgentsMdMainTest, TheCommitIsTheOneThatPinsBedrock) {
  const std::string pins = absl::StrCat(
      "git_override(\n    module_name = \"fusewire\",\n    commit = \"",
      OtherCommit(), "\",\n)\ngit_override(\n    # not ", OtherCommit(),
      "\n    module_name = \"bedrock\",\n    commit = \"", Commit(),
      "\",\n)\n");
  EXPECT_EQ(ExitCodeOfPin(Commit(), pins), 0);
  EXPECT_EQ(ExitCodeOfPin(OtherCommit(), pins), 1);
  EXPECT_EQ(ExitCodeOfPin(Commit().substr(0, 7), pins), 1);
}

TEST_F(AgentsMdMainTest, AnArchiveNamesTheCommitInItsUrl) {
  const std::string archive = absl::StrCat(
      "archive_override(module_name = \"bedrock\", urls = "
      "[\"https://x/",
      Commit(), ".tar.gz\"])");
  EXPECT_EQ(ExitCodeOfPin(Commit(), archive), 0);
  EXPECT_EQ(ExitCodeOfPin(OtherCommit(), archive), 1);
}

TEST_F(AgentsMdMainTest, AModuleFileThatPinsNoBedrockIsRefused) {
  EXPECT_EQ(ExitCodeOfPin(Commit(), ""), 1);
}

TEST_F(AgentsMdMainTest, BedrockFromADirectoryHasNoPinToCompare) {
  EXPECT_EQ(ExitCodeOfPin(Commit(),
                          "local_path_override(module_name = \"bedrock\", "
                          "path = \"..\")"),
            0);
}

TEST_F(AgentsMdMainTest, ASharedRuleNeedsAUrlAndACommit) {
  const std::string home = absl::StrCat(::testing::TempDir(), "/no_url");
  const std::string shared = absl::StrCat(home, "/docs/rules/style/a.md");
  ASSERT_THAT(MakeDirectories(home), IsOk());
  ASSERT_THAT(bedrock::WriteStringToFile(shared, kRuleText), IsOk());
  for (const std::vector<std::string> &arguments :
       {std::vector<std::string>{Template(), shared},
        {"--shared_url=https://x/blob", Template(), shared}}) {
    Result result = RunTool(arguments);
    EXPECT_EQ(result.exit_code, 1);
    EXPECT_THAT(result.output,
                HasSubstr("needs --shared_url and --shared_commit"));
  }
}

TEST_F(AgentsMdMainTest, RefusesALocalRuleOfTheNameOfASharedOne) {
  const std::string home = absl::StrCat(::testing::TempDir(), "/twice");
  const std::string shared = absl::StrCat(home, "/docs/rules/style/a.md");
  const std::string local = "docs/rules/style/a.md";
  ASSERT_THAT(MakeDirectories(home), IsOk());
  ASSERT_THAT(bedrock::WriteStringToFile(shared, kRuleText), IsOk());
  ASSERT_THAT(MakeDirectories("."), IsOk());
  ASSERT_THAT(bedrock::WriteStringToFile(local, kRuleText), IsOk());
  ASSERT_THAT(bedrock::WriteStringToFile(
                  ModuleFile(), absl::StrCat(kPinHead, Commit(), "\")\n")),
              IsOk());
  Result result = RunTool({"--shared_url=https://x",
                           absl::StrCat("--shared_commit=", Commit()),
                           absl::StrCat("--module_file=", ModuleFile()),
                           Template(), shared, local});
  EXPECT_EQ(result.exit_code, 1);
  EXPECT_THAT(result.output, HasSubstr("docs/rules/style/a.md is two files"));
}

// A shared rule and the shared template, as files of another module.
class SharedPageTest : public AgentsMdMainTest {
 protected:
  void SetUp() override {
    AgentsMdMainTest::SetUp();
    ASSERT_THAT(MakeDirectories(Home()), IsOk());
    ASSERT_THAT(bedrock::WriteStringToFile(SharedRule(), kRuleText), IsOk());
    ASSERT_THAT(bedrock::WriteStringToFile(
                    SharedTemplate(),
                    "# Shared\n\n## Rules\n\n<!-- rule: style/a -->\n"),
                IsOk());
    ASSERT_THAT(
        bedrock::WriteStringToFile(Template(), "<!-- shared rules -->\n"),
        IsOk());
  }

  // Runs the tool with `module_file` as MODULE.bazel and `left_out` as the
  // rules that the project leaves out.
  static Result RunShared(std::string_view module_file,
                          std::string_view left_out) {
    EXPECT_THAT(bedrock::WriteStringToFile(ModuleFile(), module_file), IsOk());
    EXPECT_THAT(bedrock::WriteStringToFile(LeftOut(), left_out), IsOk());
    return RunTool({"--shared_url=https://x/blob",
                    absl::StrCat("--module_file=", ModuleFile()),
                    absl::StrCat("--shared_template=", SharedTemplate()),
                    absl::StrCat("--without=", LeftOut()), Template(),
                    SharedRule()});
  }

  static std::string Home() {
    return absl::StrCat(::testing::TempDir(), "/shared");
  }
  static std::string SharedRule() {
    return absl::StrCat(Home(), "/docs/rules/style/a.md");
  }
  static std::string SharedTemplate() {
    return absl::StrCat(Home(), "/docs/rules/_agents.md");
  }
  static std::string LeftOut() {
    return absl::StrCat(::testing::TempDir(), "/left_out");
  }
};

TEST_F(SharedPageTest, LinksTheSharedRulesAtTheCommitOfTheModuleFile) {
  // The sha256 of an archive is no commit, though it is made of the same
  // digits.
  for (const std::string &pin :
       {absl::StrCat(kPinHead, Commit(), "\")\n"),
        absl::StrCat("archive_override(module_name = \"bedrock\", sha256 = "
                     "\"",
                     std::string(64, 'c'), "\", urls = [\"https://x/", Commit(),
                     ".tar.gz\"])")}) {
    Result result = RunShared(pin, "");
    EXPECT_EQ(result.exit_code, 0);
    EXPECT_THAT(result.output,
                HasSubstr(absl::StrCat("- [A](https://x/blob/", Commit(),
                                       "/docs/rules/style/a.md)")));
    EXPECT_THAT(result.output,
                HasSubstr(absl::StrCat("https://x/blob/", Commit(),
                                       "/docs/rules/index.md")));
  }
}

TEST_F(SharedPageTest, BedrockFromADirectoryIsLinkedAtMain) {
  Result result = RunShared(
      "local_path_override(module_name = \"bedrock\", path = \"..\")", "");
  EXPECT_EQ(result.exit_code, 0);
  EXPECT_THAT(result.output,
              HasSubstr("(https://x/blob/main/docs/rules/style/a.md)"));
}

TEST_F(SharedPageTest, AModuleFileWithoutACommitOfBedrockIsRefused) {
  for (std::string_view module_file :
       {"", "git_override(module_name = \"bedrock\", branch = \"main\")"}) {
    Result result = RunShared(module_file, "");
    EXPECT_EQ(result.exit_code, 1);
    EXPECT_THAT(result.output, HasSubstr("names no commit of bedrock"));
  }
}

TEST_F(SharedPageTest, ARuleIsLeftOutWithItsReason) {
  const std::string pin = absl::StrCat(kPinHead, Commit(), "\")\n");
  Result result = RunShared(pin, "style/a: Nothing here runs.\n");
  EXPECT_EQ(result.exit_code, 0);
  EXPECT_THAT(result.output, HasSubstr("Nothing here runs."));
  EXPECT_THAT(result.output, Not(HasSubstr("Code must run.")));

  result = RunShared(pin, "style/a:\n");
  EXPECT_EQ(result.exit_code, 1);
  EXPECT_THAT(result.output, HasSubstr("'style/a:' is not RULE: REASON"));
}

TEST_F(SharedPageTest, OnlyASharedRuleIsLeftOut) {
  const std::string own = "docs/rules/style/b.md";
  ASSERT_THAT(MakeDirectories("."), IsOk());
  ASSERT_THAT(bedrock::WriteStringToFile(own, kRuleText), IsOk());
  ASSERT_THAT(bedrock::WriteStringToFile(
                  ModuleFile(), absl::StrCat(kPinHead, Commit(), "\")\n")),
              IsOk());
  ASSERT_THAT(bedrock::WriteStringToFile(LeftOut(), "style/b: Why.\n"), IsOk());
  Result result = RunTool({"--shared_url=https://x/blob",
                           absl::StrCat("--module_file=", ModuleFile()),
                           absl::StrCat("--shared_template=", SharedTemplate()),
                           absl::StrCat("--without=", LeftOut()), Template(),
                           SharedRule(), own});
  EXPECT_EQ(result.exit_code, 1);
  EXPECT_THAT(result.output,
              HasSubstr("docs/rules/style/b.md is no shared rule"));
}

TEST_F(AgentsMdMainTest, PrintsTheIndexOfTheRules) {
  const std::string local = "docs/rules/style/b.md";
  ASSERT_THAT(MakeDirectories("."), IsOk());
  ASSERT_THAT(bedrock::WriteStringToFile(local, kRuleText), IsOk());
  Result result = RunTool({"index", local});
  EXPECT_EQ(result.exit_code, 0);
  EXPECT_THAT(result.output,
              HasSubstr("## style\n\n- [A](/docs/rules/style/b.md): Code must "
                        "run.\n"));
}

TEST_F(AgentsMdMainTest, CheckAcceptsThePageAndPrintsNothing) {
  Result result = RunTool({"check", Page(), Built()});
  EXPECT_EQ(result.exit_code, 0);
  EXPECT_THAT(result.output, IsEmpty());
}

TEST_F(AgentsMdMainTest, CheckRefusesAnotherPage) {
  ASSERT_THAT(bedrock::WriteStringToFile(Page(), "# Other rules\n"), IsOk());
  Result result = RunTool({"check", Page(), Built()});
  EXPECT_EQ(result.exit_code, 1);
  EXPECT_THAT(result.output,
              HasSubstr("AGENTS.md is not the page its template"));
  EXPECT_THAT(result.output,
              HasSubstr(absl::StrCat("&& install -m 644 bazel-bin/", Built())));
}

TEST_F(AgentsMdMainTest, CheckNamesTheTargetThatBuildsThePage) {
  ASSERT_THAT(MakeDirectories("."), IsOk());
  for (const auto &[built, target] :
       std::vector<std::pair<std::string, std::string>>{
           {"page.md", "//:page"},
           {"docs/rules/page.md", "//docs/rules:page"}}) {
    ASSERT_THAT(bedrock::WriteStringToFile(built, "# Other rules\n"), IsOk());
    EXPECT_THAT(
        RunTool({"check", Page(), built}).output,
        HasSubstr(absl::StrCat("bazel build ", target,
                               " && install -m 644 bazel-bin/", built)));
  }
}

TEST_F(AgentsMdMainTest, AFileThatCannotBeReadExitsOne) {
  for (const std::vector<std::string> &arguments :
       {std::vector<std::string>{Missing()},
        {Template(), Missing()},
        {"check", Missing(), Built()},
        {"check", Page(), Missing()}}) {
    Result result = RunTool(arguments);
    EXPECT_EQ(result.exit_code, 1);
    EXPECT_THAT(result.output, HasSubstr(Missing()));
  }
}

TEST_F(AgentsMdMainTest, NoArgumentsExitOneWithTheUsage) {
  Result result = RunTool({});
  EXPECT_EQ(result.exit_code, 1);
  EXPECT_THAT(result.output,
              HasSubstr("usage: agents_md TEMPLATE FILE... or agents_md check "
                        "PAGE BUILT"));
}

}  // namespace
}  // namespace groundrules
