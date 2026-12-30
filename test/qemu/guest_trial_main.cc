// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include <cstdio>

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/escaping.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "bedrock/environment.h"
#include "bedrock/span_of.h"
#include "bedrock/testonly/files.h"
#include "test/qemu/guest_trial.h"
#include "weakens/command_runner.h"
#include "weakens/process_runner.h"

namespace dcfs {
namespace {

bool ConcreteLabel(std::string_view label) {
  size_t colon = label.find(':');
  return label.starts_with("//") && colon != std::string_view::npos &&
         colon + 1 < label.size() &&
         label.find_first_of(" *?\t\r\n", 2) == std::string_view::npos &&
         !label.ends_with(":all") && !label.ends_with(":all-targets");
}

bool RunTrial(groundrules::ProcessRunner &runner,
              std::vector<std::string> command, std::string_view stage,
              std::string_view label) {
  command.emplace_back("--nocache_test_results");
  command.emplace_back("--flaky_test_attempts=1");
  command.emplace_back("--test_output=all");
  command.emplace_back("--test_summary=short");
  command.emplace_back("--color=no");
  command.emplace_back("--curses=no");
  command.emplace_back(label);
  absl::PrintF("%s %s\n", stage, label);
  static_cast<void>(std::fflush(stdout));

  absl::StatusOr<groundrules::CommandResult> run = runner.Run(command);
  if (!run.ok()) {
    absl::FPrintF(stderr, "%s\n", run.status().ToString());
    return false;
  }
  if (run->exit_code != 0) absl::FPrintF(stderr, "%s\n", run->output);
  GuestTrialStats stats = ReadGuestTrialStats(run->output);
  absl::PrintF(
      "  verdict=%s cases=%d skips=%d real_seconds=%s\n",
      run->exit_code == 0 ? "PASS" : "FAIL", stats.cases, stats.skips,
      stats.real_seconds ? absl::StrFormat("%.1f", *stats.real_seconds)
                         : "unavailable");
  return run->exit_code == 0;
}

absl::StatusOr<int> Main(std::span<const std::string_view> words) {
  constexpr size_t kLabelIndex = 2;
  if (words.size() <= kLabelIndex || !ConcreteLabel(words[kLabelIndex])) {
    absl::FPrintF(stderr,
                  "usage: guest_trial //package:test "
                  "[BAZEL [STARTUP_OPTIONS...]] [-- TEST_OPTIONS...]\n");
    return 2;
  }
  auto env = bedrock::ReadEnvironment();
  if (env["BUILD_WORKSPACE_DIRECTORY"].empty()) {
    absl::FPrintF(stderr, "guest_trial: start with bazel run\n");
    return 2;
  }
  std::string label(words[kLabelIndex]);
  auto arguments = words.subspan(kLabelIndex + 1);
  std::vector<std::string> command;
  auto arg = arguments.begin();
  for (; arg != arguments.end() && *arg != "--"; ++arg) {
    command.emplace_back(*arg);
  }
  if (command.empty()) command.emplace_back("bazel");
  command.emplace_back("test");
  if (arg != arguments.end()) {
    command.insert(command.end(), arg + 1, arguments.end());
  }

  groundrules::ProcessRunner runner(env["PATH"],
                                    env["BUILD_WORKSPACE_DIRECTORY"]);
  auto run = [&](bool alternate) -> absl::StatusOr<bool> {
    ASSIGN_OR_RETURN(auto request, ScopedTmpfsDirectory::Create("guest-trial-"));
    for (std::string_view file : {"/REPO.bazel", "/BUILD.bazel"}) {
      RETURN_IF_ERROR(WriteStringToFile(absl::StrCat(request.path(), file), ""));
    }
    std::string quoted = absl::StrCat("\"", absl::CEscape(label), "\"\n");
    RETURN_IF_ERROR(WriteStringToFile(
        absl::StrCat(request.path(), "/original.bzl"),
        absl::StrCat("ORIGINAL_LABEL = ", quoted)));
    RETURN_IF_ERROR(WriteStringToFile(
        absl::StrCat(request.path(), "/request.bzl"),
        alternate ? absl::StrCat("TRIAL_LABEL = ", quoted)
                  : "TRIAL_LABEL = \"\"\n"));
    std::vector<std::string> trial_command = command;
    trial_command.push_back(
        absl::StrCat("--override_repository=", words[1], "=", request.path()));
    return RunTrial(runner, trial_command, alternate ? "alternate" : "original",
                    alternate ? label + "_guest_trial" : label);
  };
  ASSIGN_OR_RETURN(bool original, run(false));
  ASSIGN_OR_RETURN(bool alternate, run(true));
  return original && alternate ? 0 : 1;
}

}  // namespace
}  // namespace dcfs

int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::vector<std::string_view> words;
  for (std::string_view word : bedrock::SpanOf(argv, static_cast<size_t>(argc))) {
    words.push_back(word);
  }
  absl::StatusOr<int> code = dcfs::Main(words);
  if (code.ok()) return *code;
  absl::FPrintF(stderr, "guest_trial: %s\n", code.status().ToString());
  return 2;
}
