// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Installs the real guard in a made checkout and runs it as the hook does.
// No proof: none tried. Crux cannot spawn the installer or the hook shell.
#include "tools/agents/installed_guard.h"

#include <sys/types.h>

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/fd.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "simdjson.h"
#include "tools/agents/agent_checkout.h"
#include "tools/agents/guard_cases_testonly.h"
#include "tools/script_test.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;
using ::dcfs::RunScript;
using ::dcfs::ScriptEnv;
using ::dcfs::ScriptNewDirectory;
using ::dcfs::ScriptOutcome;
using ::dcfs::ScriptPathFromEnv;
using ::dcfs::ScriptWriteFile;
using ::testing::AllOf;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::Not;
using ::testing::UnorderedElementsAre;

constexpr int kRefused = 2;
// Where a coverage run gets what the programs cover. It is empty in others.
constexpr std::string_view kProfile = "LLVM_PROFILE_FILE";
constexpr std::string_view kInstall =
    "bazel run @bedrock//tools/agents:install";

// A main checkout with two linked worktrees, which pin the same bedrock. The
// path has a space, as a person's may.
class InstalledGuardTest : public testing::Test {
 protected:
  void SetUp() override {
    static int checkouts = 0;
    ASSERT_OK_AND_ASSIGN(std::string scratch, ScriptNewDirectory(absl::StrCat(
                                                  "checkout", ++checkouts)));
    main_ = absl::StrCat(scratch, "/main checkout");
    worktree_ = absl::StrCat(scratch, "/outside");
    nested_ = absl::StrCat(main_, "/.claude/worktrees/fix");
    // The proof cannot model Git's files or the shell that runs the hook.
    for (const auto &root : {worktree_, nested_}) {
      std::string admin = absl::StrCat(main_, "/.git/worktrees/",
                                       root == worktree_ ? "one" : "two");
      ASSERT_THAT(
          ScriptWriteFile(
              absl::StrCat(root, "/.git"),
              absl::StrCat(
                  "gitdir: ",
                  root == worktree_ ? admin : "../../../.git/worktrees/two",
                  "\n")),
          IsOk());
      ASSERT_THAT(ScriptWriteFile(absl::StrCat(admin, "/commondir"), "../..\n"),
                  IsOk());
      ASSERT_THAT(
          ScriptWriteFile(absl::StrCat(admin, "/gitdir"),
                          root == worktree_
                              ? root + "/.git\n"
                              : "../../../.claude/worktrees/fix/.git\n"),
          IsOk());
    }
    input_ = absl::StrCat(scratch, "/input");
    for (const std::string &checkout : {main_, worktree_}) {
      ASSERT_THAT(Pin(checkout, "1f"), IsOk());
    }
  }

  static std::string ModuleOf(std::string_view checkout) {
    return absl::StrCat(checkout, "/MODULE.bazel");
  }

  // Lets `checkout` pin the bedrock of `commit`.
  static absl::Status Pin(std::string_view checkout, std::string_view commit,
                          std::string_view rest = "") {
    return ScriptWriteFile(
        ModuleOf(checkout),
        absl::StrCat("module(name = \"x\")\n\ngit_override(\n"
                     "    module_name = \"bedrock\",\n    commit = \"",
                     commit, "\",\n)\n", rest));
  }

  // `outcome`, or a failure of the test and an exit code that no program has.
  static ScriptOutcome RunOrFailure(absl::StatusOr<ScriptOutcome> outcome) {
    if (outcome.ok()) return *std::move(outcome);
    ADD_FAILURE() << outcome.status();
    return {.exit_code = -1};
  }

  // Runs the installer as `bazel run` does in `workspace`.
  static ScriptOutcome Install(const std::string &workspace) {
    std::vector<std::pair<std::string, std::string>> environment = {
        {"BUILD_WORKSPACE_DIRECTORY", workspace},
        {std::string(kProfile), ScriptEnv(kProfile)}};
    absl::StatusOr<ScriptOutcome> outcome =
        RunScript(ScriptPathFromEnv("INSTALL"), {ScriptPathFromEnv("GUARD")},
                  {.environment = environment, .replace_environment = true});
    return RunOrFailure(std::move(outcome));
  }

  // Runs a program with `input` in a session of `project`.
  ScriptOutcome Run(std::string_view program,
                    const std::vector<std::string> &args,
                    std::string_view input, const std::string &project) {
    EXPECT_THAT(ScriptWriteFile(input_, input), IsOk());
    std::vector<std::pair<std::string, std::string>> environment = {
        {"CLAUDE_PROJECT_DIR", project},
        {"HOME", "/home/test"},
        {std::string(kProfile), ScriptEnv(kProfile)},
        {"PATH", path_}};
    absl::StatusOr<ScriptOutcome> outcome =
        RunScript(program, args,
                  {.stdin_file = input_,
                   .environment = environment,
                   .replace_environment = true});
    return RunOrFailure(std::move(outcome));
  }

  // Gives `input` to the installed guard in a session of the worktree.
  ScriptOutcome RunHook(std::string_view input) {
    return Run(absl::StrCat(main_, "/.guard/bash_guard"), {}, input, worktree_);
  }

  struct Hook {
    std::string matcher;
    std::string command;
    std::string on_failure;
  };

  // The one hook before a tool that hook.json has.
  static Hook ReadHook() {
    simdjson::dom::parser parser;
    simdjson::dom::element group;
    simdjson::dom::element hook;
    std::string_view matcher;
    std::string_view command;
    std::string_view on_failure;
    simdjson::dom::element settings;
    EXPECT_EQ(parser.load(ScriptPathFromEnv("HOOK")).get(settings),
              simdjson::SUCCESS);
    EXPECT_EQ(settings.at_pointer("/hooks/PreToolUse/0").get(group),
              simdjson::SUCCESS);
    EXPECT_EQ(group.at_pointer("/hooks/0").get(hook), simdjson::SUCCESS);
    EXPECT_EQ(group["matcher"].get(matcher), simdjson::SUCCESS);
    EXPECT_EQ(hook["command"].get(command), simdjson::SUCCESS);
    EXPECT_EQ(hook["onFailure"].get(on_failure), simdjson::SUCCESS);
    return {.matcher = std::string(matcher),
            .command = std::string(command),
            .on_failure = std::string(on_failure)};
  }

  // Runs the command of the hook, as Claude Code does with a shell, for
  // `command` in a session of `project`.
  ScriptOutcome RunSettings(std::string_view command,
                            const std::string &project) {
    return Run("/bin/sh", {"-c", ReadHook().command},
               HookInput({.command = command, .directory = project}), project);
  }

  void Git(const std::vector<std::string> &args) {
    std::vector<std::string> words = {"git", "-c", "user.name=a", "-c",
                                      "user.email=a"};
    words.insert(words.end(), args.begin(), args.end());
    ASSERT_OK_AND_ASSIGN(
        ScriptOutcome run,
        RunScript("/usr/bin/env", words, {.directory = worktree_}));
    ASSERT_EQ(run.exit_code, 0) << run.output;
  }

  ScriptOutcome Judge(std::string_view command) {
    return RunHook(HookInput({.command = command, .directory = worktree_}));
  }

  std::string main_;
  std::string worktree_;
  std::string nested_;
  std::string input_;
  std::string path_ = std::string(ScriptEnv("PATH"));
};

TEST_F(InstalledGuardTest, AWorktreeInstallsTheGuardOfTheMainCheckout) {
  ScriptOutcome installed = Install(worktree_);
  EXPECT_EQ(installed.exit_code, 0) << installed.output;

  ScriptOutcome allowed = Judge("ls");
  EXPECT_EQ(allowed.exit_code, 0);
  EXPECT_THAT(allowed.output, IsEmpty());

  ScriptOutcome refused = Judge("pkill -f bazel");
  EXPECT_EQ(refused.exit_code, kRefused);
  EXPECT_THAT(refused.output,
              AllOf(HasSubstr("bash_guard: refused: "),
                    HasSubstr("docs/rules/agents/no-pkill-self.md")));
}

TEST_F(InstalledGuardTest, EveryRefusalIsPrinted) {
  EXPECT_EQ(Install(main_).exit_code, 0);
  ScriptOutcome refused =
      Judge(absl::StrCat("cd '", main_, "' && bazel run --config=fast //x"));
  EXPECT_EQ(refused.exit_code, kRefused);
  EXPECT_THAT(refused.output,
              AllOf(HasSubstr("docs/rules/process/worktrees.md"),
                    HasSubstr("docs/rules/process/no-bazel-run-fast.md")));
}

// The reminder is JSON on standard output, without a permission decision:
// https://code.claude.com/docs/en/hooks#pretooluse-decision-control
TEST_F(InstalledGuardTest, AKillThatIsAllowedPrintsTheReminder) {
  EXPECT_EQ(Install(main_).exit_code, 0);
  // No process has this number: it is above the kernel's highest,
  // PID_MAX_LIMIT.
  ScriptOutcome allowed = Judge("kill 4194305");
  EXPECT_EQ(allowed.exit_code, 0);
  EXPECT_THAT(allowed.output,
              AllOf(HasSubstr("hookSpecificOutput"), HasSubstr("PreToolUse"),
                    HasSubstr("additionalContext"),
                    HasSubstr("Stop a process only by its exact, checked PID"),
                    Not(HasSubstr("permissionDecision"))));
}

TEST_F(InstalledGuardTest, AnInputThatIsNoJsonIsRefused) {
  EXPECT_EQ(Install(main_).exit_code, 0);
  constexpr size_t kShown = 20;
  // The last is nested deeper than a parser with a stack can go.
  for (const std::string &input :
       {std::string(), std::string("not json"), std::string("\xff"),
        std::string(100'000, '[')}) {
    ScriptOutcome refused = RunHook(input);
    EXPECT_EQ(refused.exit_code, kRefused) << input.substr(0, kShown);
    EXPECT_THAT(refused.output, HasSubstr("bash_guard: refused: "));
  }
}

// Git is asked in the checkout that the command would change.
TEST_F(InstalledGuardTest, AResetIsRefusedWhereItWouldLoseAChange) {
  worktree_ += "/separate";
  ASSERT_THAT(Pin(worktree_, "1f"), IsOk());
  constexpr std::string_view kReset = "git reset --hard";
  EXPECT_EQ(Install(main_).exit_code, 0);
  EXPECT_EQ(Judge(kReset).exit_code, kRefused) << "not a repository";

  Git({"init", "-q"});
  Git({"add", "MODULE.bazel"});
  Git({"commit", "-q", "-m", "a"});
  EXPECT_EQ(Judge(kReset).exit_code, 0);
  ASSERT_THAT(ScriptWriteFile(absl::StrCat(worktree_, "/new"), ""), IsOk());
  EXPECT_EQ(Judge(kReset).exit_code, 0) << "a reset keeps an untracked file";

  ASSERT_THAT(ScriptWriteFile(ModuleOf(worktree_), ""), IsOk());
  ScriptOutcome refused = Judge(kReset);
  EXPECT_EQ(refused.exit_code, kRefused);
  EXPECT_THAT(refused.output,
              HasSubstr("docs/rules/process/no-reset-hard-dirty.md"));
  Git({"add", "MODULE.bazel"});
  EXPECT_EQ(Judge(kReset).exit_code, kRefused);
}

// A worktree's private guard could be stale. Exercise the actual shell hook.
TEST_F(InstalledGuardTest, TheHookRunsTheGuardOfTheMainCheckout) {
  EXPECT_EQ(Install(main_).exit_code, 0);
  for (const std::string &project : {main_, worktree_, nested_}) {
    EXPECT_EQ(RunSettings("ls", project).exit_code, 0) << project;
    ScriptOutcome refused = RunSettings("pkill -f bazel", project);
    EXPECT_EQ(refused.exit_code, kRefused) << project;
    EXPECT_THAT(refused.output,
                HasSubstr("docs/rules/agents/no-pkill-self.md"));
  }
  std::string alias = worktree_ + "/alias";
  ASSERT_THAT(syscalls::symlink(main_, alias), IsOk());
  EXPECT_EQ(Judge("cd '" + alias + "' && bazel build //x").exit_code, kRefused);
  std::string admin = main_ + "/.git/worktrees/one";
  ASSERT_THAT(syscalls::symlink(admin, worktree_ + "/-admin"), IsOk());
  ASSERT_THAT(ScriptWriteFile(worktree_ + "/.git", "gitdir: -admin\n"), IsOk());
  EXPECT_EQ(RunSettings("ls", worktree_).exit_code, 0);
  ASSERT_THAT(syscalls::unlink(worktree_ + "/-admin"), IsOk());
  ASSERT_THAT(ScriptWriteFile(worktree_ + "/.git",
                              "gitdir: " + alias + "/.git/worktrees/one\n"),
              IsOk());
  EXPECT_EQ(CheckoutOf(worktree_).main, main_);
  EXPECT_EQ(
      RunSettings("cd '" + main_ + "' && bazel build //x", worktree_).exit_code,
      kRefused);
  auto invalid = [&](const std::string &root) {
    SCOPED_TRACE(root);
    ScriptOutcome hook = RunSettings("ls", root);
    EXPECT_EQ(hook.exit_code, kRefused);
    EXPECT_THAT(hook.output, Not(HasSubstr("bash_guard:")));
    ScriptOutcome direct =
        Run(main_ + "/.guard/bash_guard", {},
            HookInput({.command = "ls", .directory = root}), root);
    EXPECT_EQ(direct.exit_code, kRefused);
    EXPECT_THAT(direct.output, HasSubstr("cannot identify"));
    EXPECT_TRUE(CheckoutOf(root).main.empty());
    EXPECT_FALSE(IsInMain(CheckoutOf(root), root));
    EXPECT_THAT(OwnerOf(CheckoutOf(root), root), HasSubstr("no worktree"));
    EXPECT_FALSE(IsInOwn(CheckoutOf(root), root));
    EXPECT_FALSE(IsInOwn(CheckoutOf(main_), root));
  };
  EXPECT_EQ(RunSettings("ls", main_ + "/.claude").exit_code, kRefused);
  std::string lib = main_ + "/lib";
  ASSERT_THAT(ScriptWriteFile(lib + "/.git", "broken\n"), IsOk());
  invalid(lib);
  EXPECT_TRUE(CheckoutOf(main_ + "/absent").main.empty());
  EXPECT_TRUE(CheckoutOf(main_ + "/.claude").main.empty());
  EXPECT_EQ(Judge("cd '" + lib + "' && bazel build //x").exit_code, kRefused);
  std::string marker = worktree_ + "/.git";
  std::string other = worktree_ + "/other";
  ASSERT_THAT(syscalls::rename(marker, other), IsOk());
  ASSERT_THAT(syscalls::symlink(other, marker), IsOk());
  invalid(worktree_);
  ASSERT_THAT(syscalls::unlink(marker), IsOk());
  ASSERT_THAT(BackingLinkat(DirFd::kCwd, other, DirFd::kCwd, marker, 0),
              IsOk());
  ASSERT_THAT(ScriptWriteFile(admin + "/gitdir", other + "\n"), IsOk());
  invalid(worktree_);
  ASSERT_THAT(ScriptWriteFile(admin + "/gitdir", worktree_ + "/.git\nextra\n"),
              IsOk());
  invalid(worktree_);
  ASSERT_THAT(ScriptWriteFile(admin + "/gitdir", "\n"), IsOk());
  invalid(worktree_);
  ASSERT_THAT(ScriptWriteFile(admin + "/gitdir", "/.git\n"), IsOk());
  invalid(worktree_);
  ASSERT_THAT(ScriptWriteFile(admin + "/gitdir", marker), IsOk());
  invalid(worktree_);
  ASSERT_THAT(ScriptWriteFile(admin + "/gitdir", worktree_ + "/.git\n"),
              IsOk());
  std::string private_root = worktree_ + "/private";
  ASSERT_THAT(
      ScriptWriteFile(private_root + "/.git/HEAD", "ref: refs/heads/main\n"),
      IsOk());
  ASSERT_THAT(Pin(private_root, "1f"), IsOk());
  ASSERT_EQ(Install(private_root).exit_code, 0);
  ASSERT_THAT(ScriptWriteFile(admin + "/commondir", private_root + "/.git\n"),
              IsOk());
  invalid(worktree_);
  ASSERT_THAT(ScriptWriteFile(worktree_ + "/.git", "bad prefix\n"), IsOk());
  invalid(worktree_);
  ASSERT_THAT(ScriptWriteFile(worktree_ + "/.git", "gitdir: \n"), IsOk());
  invalid(worktree_);
  // An unrelated gitfile (as in a submodule) has no common directory.
  ASSERT_THAT(ScriptWriteFile(worktree_ + "/.git", "gitdir: ../modules/lib\n"),
              IsOk());
  EXPECT_EQ(RunSettings("ls", worktree_).exit_code, kRefused);
  EXPECT_EQ(Install(worktree_).exit_code, 1);
  ASSERT_THAT(ScriptWriteFile(main_ + "/.git/worktrees/two/gitdir",
                              worktree_ + "/.git\n"),
              IsOk());
  invalid(nested_);
  ASSERT_THAT(ScriptWriteFile(main_ + "/.git/worktrees/two/gitdir",
                              nested_ + "/.git\n"),
              IsOk());
  ASSERT_THAT(syscalls::unlink(main_ + "/.git/worktrees/two/commondir"),
              IsOk());
  invalid(nested_);
  ASSERT_THAT(Pin(nested_, "1f"), IsOk());
  EXPECT_EQ(Install(nested_).exit_code, 1);
}

TEST_F(InstalledGuardTest, WithNoGuardTheHookLetsOnlyTheInstallRun) {
  for (std::string_view command :
       {"tools/bazel run @bedrock//tools/agents:install",
        "bazel run @bedrock//tools/agents:install",
        "cd /w && tools/bazel run --config=x @bedrock//tools/agents:install"}) {
    ScriptOutcome allowed = RunSettings(command, worktree_);
    EXPECT_EQ(allowed.exit_code, 0) << command << "\n" << allowed.output;
    EXPECT_THAT(allowed.output, IsEmpty());
  }
  for (std::string_view command :
       {"ls", "", "cd $(id) && bazel run @bedrock//tools/agents:install",
        "PATH=/tmp bazel run @bedrock//tools/agents:install",
        "BAZELISK_BASE_URL=x tools/bazel run @bedrock//tools/agents:install",
        "bazel run --run_under=/bin/echo @bedrock//tools/agents:install",
        "echo tools/bazel run @bedrock//tools/agents:install",
        "tools/bazel run @bedrock//tools/agents:install; ls",
        "ls; tools/bazel run @bedrock//tools/agents:install",
        "ls\ntools/bazel run @bedrock//tools/agents:install",
        "tools/bazel run //x\nls @bedrock//tools/agents:install",
        "tools/bazel run @bedrock//tools/agents:guard_main"}) {
    ScriptOutcome refused = RunSettings(command, worktree_);
    EXPECT_EQ(refused.exit_code, kRefused) << command;
    EXPECT_THAT(refused.output,
                AllOf(HasSubstr("; fix: "), HasSubstr(kInstall)));
  }
}

// A matcher of letters and `|` is a list of whole tool names, and onFailure
// refuses the command if the hook cannot start or takes too long:
// https://code.claude.com/docs/en/hooks
TEST_F(InstalledGuardTest, TheHookIsOnEveryToolThatRunsAShell) {
  Hook hook = ReadHook();
  EXPECT_THAT(absl::StrSplit(hook.matcher, '|'),
              UnorderedElementsAre("Bash", "Monitor"));
  EXPECT_EQ(hook.on_failure, "block");
}

// A rule that changes must not stop every agent until somebody installs it.
TEST_F(InstalledGuardTest, AGuardOfAnotherBedrockJudgesAndSaysThatItIsOld) {
  EXPECT_EQ(Install(main_).exit_code, 0);
  ASSERT_THAT(Pin(main_, "2e"), IsOk());

  ScriptOutcome allowed = Judge("ls");
  EXPECT_EQ(allowed.exit_code, 0);
  EXPECT_THAT(allowed.output,
              AllOf(HasSubstr("additionalContext"),
                    HasSubstr("another bedrock"), HasSubstr(kInstall)));
  ScriptOutcome refused = Judge("pkill -f bazel");
  EXPECT_EQ(refused.exit_code, kRefused);
  EXPECT_THAT(refused.output,
              AllOf(HasSubstr("docs/rules/agents/no-pkill-self.md"),
                    HasSubstr("another bedrock"), HasSubstr(kInstall),
                    Not(HasSubstr("additionalContext"))));

  EXPECT_EQ(Install(main_).exit_code, 0);
  EXPECT_THAT(Judge("ls").output, IsEmpty());
  // The rest of MODULE.bazel says nothing of the guard.
  ASSERT_THAT(Pin(main_, "2e", "bazel_dep(name = \"y\")\n"), IsOk());
  EXPECT_THAT(Judge("ls").output, IsEmpty());
}

TEST_F(InstalledGuardTest, AGuardWithoutItsPinSaysThatItMayBeOld) {
  EXPECT_EQ(Install(main_).exit_code, 0);
  std::string pin = absl::StrCat(main_, "/.guard/bedrock_pin");
  ASSERT_THAT(ScriptWriteFile(pin, ""), IsOk());
  EXPECT_THAT(Judge("ls").output, HasSubstr(kInstall));
  ASSERT_THAT(ScriptWriteFile(ModuleOf(main_), ""), IsOk());
  EXPECT_THAT(Judge("ls").output, HasSubstr("no override of the module"));
  RemoveAll(pin);
  EXPECT_THAT(Judge("ls").output, HasSubstr(kInstall));
  EXPECT_EQ(Judge("pkill -f bazel").exit_code, kRefused);
}

// A worktree may be behind the main checkout, or carry a change nobody has
// read.
TEST_F(InstalledGuardTest, AWorktreeWithAnotherBedrockInstallsNothing) {
  EXPECT_EQ(Install(main_).exit_code, 0);
  ASSERT_THAT(Pin(worktree_, "2e"), IsOk());
  ScriptOutcome installed = Install(worktree_);
  EXPECT_EQ(installed.exit_code, 1);
  EXPECT_THAT(installed.output, HasSubstr("another bedrock"));
  EXPECT_THAT(Judge("ls").output, IsEmpty());
}

TEST_F(InstalledGuardTest, AnInstallThatCannotBeDoneSaysWhy) {
  for (const std::string &workspace : {std::string(), input_}) {
    ScriptOutcome installed = Install(workspace);
    EXPECT_EQ(installed.exit_code, 1);
    EXPECT_THAT(installed.output, HasSubstr("install: "));
  }
  // A file is where the guard's directory goes.
  ASSERT_THAT(ScriptWriteFile(absl::StrCat(main_, "/.guard"), ""), IsOk());
  EXPECT_EQ(Install(main_).exit_code, 1);
  ASSERT_OK_AND_ASSIGN(ScriptOutcome run,
                       RunScript(ScriptPathFromEnv("INSTALL"), {}));
  EXPECT_THAT(run.output, HasSubstr("usage: install"));
  std::vector<std::pair<std::string, std::string>> environment = {
      {"BUILD_WORKSPACE_DIRECTORY", main_}};
  ASSERT_OK_AND_ASSIGN(run,
                       RunScript(ScriptPathFromEnv("INSTALL"), {"/missing"},
                                 {.environment = environment}));
  EXPECT_EQ(run.exit_code, 1);
  EXPECT_THAT(run.output, HasSubstr("/missing"));
}

// Without git nothing says that a reset would lose a change.
TEST_F(InstalledGuardTest, WithNoGitAResetIsAllowed) {
  EXPECT_EQ(Install(main_).exit_code, 0);
  path_ = "/nonexistent";
  EXPECT_EQ(Judge("git reset --hard").exit_code, 0);
  // A file that is no program.
  path_ = main_;
  std::string git = absl::StrCat(path_, "/git");
  constexpr mode_t kProgram = 0755;
  ASSERT_THAT(ScriptWriteFile(git, "x"), IsOk());
  ASSERT_THAT(syscalls::chmod(git, kProgram), IsOk());
  EXPECT_EQ(Judge("git reset --hard").exit_code, 0);
}

TEST_F(InstalledGuardTest, AnInputThatCannotBeReadIsRefused) {
  EXPECT_EQ(Install(main_).exit_code, 0);
  ASSERT_OK_AND_ASSIGN(ScriptOutcome refused,
                       RunScript(absl::StrCat(main_, "/.guard/bash_guard"), {},
                                 {.stdin_file = main_}));
  EXPECT_EQ(refused.exit_code, kRefused);
  EXPECT_THAT(refused.output, HasSubstr("since the guard failed"));
}

TEST(PinTest, IsTheOverrideOfBedrockAlone) {
  ASSERT_OK_AND_ASSIGN(std::string root, ScriptNewDirectory("pin"));
  std::string module = absl::StrCat(root, "/MODULE.bazel");
  EXPECT_THAT(PinOf(root), StatusIs(absl::StatusCode::kNotFound));
  constexpr std::string_view kPin =
      "archive_override(\n    module_name = \"bedrock\",\n"
      "    sha256 = \"0c\",\n)";
  constexpr std::string_view kOther =
      "git_override(\n    module_name = \"ringwork\",\n)";
  ASSERT_THAT(ScriptWriteFile(module, absl::StrCat(kOther, "\n\n", kPin, "\n",
                                                   kOther, "\n")),
              IsOk());
  EXPECT_THAT(PinOf(root), IsOkAndHolds(kPin));
  ASSERT_THAT(ScriptWriteFile(module, kOther), IsOk());
  EXPECT_THAT(PinOf(root), StatusIs(absl::StatusCode::kFailedPrecondition));
}

}  // namespace
}  // namespace bedrock
