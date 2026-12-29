// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/agents/guard_cases_testonly.h"

#include <sys/types.h>

#include <string>
#include <string_view>
#include <vector>

#include "absl/base/no_destructor.h"
#include "absl/status/status_matchers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_replace.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "groundrules/refusal.h"
#include "tools/agents/bash_guard.h"
#include "tools/agents/hook_json.h"
#include "tools/agents/process_table.h"
#include "tools/script_test.h"

namespace bedrock {

using ::dcfs::ScriptNewDirectory;
using ::dcfs::ScriptWriteFile;
using ::groundrules::Refusal;

using ::absl_testing::IsOk;

const std::string &TestHome() {
  static const absl::NoDestructor<std::string> kPath(
      dcfs::ScriptEnv("TEST_TMPDIR"));
  return *kPath;
}

const std::string &TestMain() {
  static const absl::NoDestructor<std::string> kPath(TestHome() + "/project");
  return *kPath;
}

const std::string &TestWorktree() {
  static const absl::NoDestructor<std::string> kPath(TestMain() +
                                                     "/trees/mine");
  return *kPath;
}

const std::string &TestOtherWorktree() {
  static const absl::NoDestructor<std::string> kPath(TestMain() +
                                                     "/trees/other");
  return *kPath;
}

const std::string &TestQuietWorktree() {
  static const absl::NoDestructor<std::string> kPath(TestHome() + "/quiet");
  return *kPath;
}

// Git's files and /proc are outside the proof model.
FakeProcesses::FakeProcesses() {
  for (const std::string &root :
       {TestWorktree(), TestOtherWorktree(), TestQuietWorktree()}) {
    std::string admin =
        TestMain() + "/.git/worktrees/" + root.substr(root.rfind('/') + 1);
    EXPECT_THAT(ScriptWriteFile(root + "/.git", "gitdir: " + admin + "\n"),
                IsOk());
    EXPECT_THAT(ScriptWriteFile(admin + "/commondir", "../..\n"), IsOk());
    EXPECT_THAT(ScriptWriteFile(admin + "/gitdir", root + "/.git\n"), IsOk());
  }
  static int tables = 0;
  // An error ends the test with its message.
  root_ = *ScriptNewDirectory(absl::StrCat("proc", ++tables));
  Add({.pid = kCaller,
       .name = "claude",
       .directory = TestWorktree(),
       .parent = 1});
  Add({.pid = kHook,
       .name = "bash_guard",
       .directory = TestWorktree(),
       .parent = kCaller,
       .session = kCaller});
  Add({.pid = kOtherAgent,
       .name = "claude",
       .directory = TestOtherWorktree(),
       .parent = 1});
  Add({.pid = kForeign,
       .name = "sleep",
       .directory = TestOtherWorktree(),
       .command_line = "sleep 600"});
}

void FakeProcesses::Write(pid_t pid, std::string_view name,
                          std::string_view text) const {
  EXPECT_THAT(ScriptWriteFile(absl::StrCat(root_, "/", pid, "/", name), text),
              IsOk());
}

void FakeProcesses::Break(pid_t pid, std::string_view name) const {
  std::string path = absl::StrCat(root_, "/", pid, "/", name);
  RemoveAll(path);
  // read(2) of a directory fails.
  EXPECT_THAT(MakeDirectory(path), IsOk());
}

void FakeProcesses::Add(const FakeProcess &process) const {
  std::string directory = absl::StrCat(root_, "/", process.pid);
  RemoveAll(directory);
  pid_t session = process.session == 0 ? process.pid : process.session;
  Write(process.pid, "stat",
        absl::StrCat(process.pid, " (", process.name, ") S ", process.parent,
                     " ", process.pid, " ", session, " 0 -1 0\n"));
  Write(process.pid, "comm", absl::StrCat(process.name, "\n"));
  std::string_view line =
      process.command_line.empty() ? process.name : process.command_line;
  std::string_view end_of_word("\0", 1);
  Write(process.pid, "cmdline",
        absl::StrCat(absl::StrReplaceAll(line, {{" ", end_of_word}}),
                     end_of_word));
  if (!process.directory.empty()) {
    EXPECT_THAT(
        syscalls::symlink(process.directory, absl::StrCat(directory, "/cwd")),
        IsOk());
  }
  if (process.launched_by.has_value()) {
    Write(process.pid, "environ",
          absl::StrCat("HOME=/home/test", end_of_word,
                       "CLAUDE_CODE_SESSION_ID=", *process.launched_by,
                       end_of_word));
  }
}

ProcessTable FakeProcesses::Table(pid_t self, uid_t user) const {
  return ProcessTable({.root = root_, .self = self, .user = user});
}

ProcessTable FakeProcesses::Table() const {
  return Table(kHook, syscalls::getuid());
}

std::string HookInput(const HookCall &call) {
  std::string agent = call.agent.empty() ? ""
                                         : absl::StrCat(R"(, "agent_id": )",
                                                        JsonString(call.agent));
  return absl::StrCat(R"({"hook_event_name": "PreToolUse", "tool_name": )",
                      JsonString(call.tool), R"(, "cwd": )",
                      JsonString(call.directory),
                      R"(, "tool_input": {"command": )",
                      JsonString(call.command), "}", agent, "}");
}

std::vector<std::string> RulesOf(const GuardVerdict &verdict) {
  std::vector<std::string> rules;
  rules.reserve(verdict.refusals.size());
  for (const Refusal &refusal : verdict.refusals) {
    rules.emplace_back(refusal.rule());
  }
  return rules;
}

}  // namespace bedrock
