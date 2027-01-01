// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/own_mistakes/checkouts.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "absl/base/no_destructor.h"
#include "absl/functional/function_ref.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/strings/str_split.h"
#include "bedrock/status.h"
#include "bedrock/syscalls.h"
#include "bedrock/whole_file.h"
#include "re2/re2.h"
#include "tools/own_mistakes/workers/workers.h"
#include "weakens/command_runner.h"

namespace bedrock {
namespace {

// What a program prints, which must end well.
absl::StatusOr<std::string> Ask(groundrules::CommandRunner &runner,
                                const std::vector<std::string> &command) {
  ASSIGN_OR_RETURN(groundrules::CommandResult result, runner.Run(command));
  if (result.exit_code != 0) {
    return InternalErrorBuilder()
           << absl::StrJoin(command, " ") << " ended with " << result.exit_code
           << ": " << result.output;
  }
  return std::move(result.output);
}

// Copies the files for Bazel that git ignores at the root of `from`, such as
// user.bazelrc, without which `to` would build another way.
absl::Status CopySettings(groundrules::CommandRunner &runner,
                          const std::string &from, const std::string &to) {
  ASSIGN_OR_RETURN(std::string ignored,
                   Ask(runner, {"git", "ls-files", "--others", "--ignored",
                                "--exclude-standard", "--directory"}));
  for (std::string_view name :
       absl::StrSplit(ignored, '\n', absl::SkipEmpty())) {
    if (absl::StrContains(name, '/') || !name.ends_with(".bazelrc")) continue;
    ASSIGN_OR_RETURN(std::string text,
                     ReadFileToString(absl::StrCat(from, "/", name)));
    RETURN_IF_ERROR(WriteStringToFile(absl::StrCat(to, "/", name), text));
  }
  return absl::OkStatus();
}

}  // namespace

int WorkersOn(unsigned int cpus, std::string_view loadavg,
              std::string_view meminfo) {
  // The first number of loadavg, of which the whole ones are taken.
  std::string_view whole = loadavg.substr(0, loadavg.find('.'));
  uint32_t busy = cpus;  // all, if it does not say
  uint32_t load = 0;
  if (absl::SimpleAtoi(whole, &load)) busy = load;
  static const absl::NoDestructor<RE2> kAvailable(
      R"(MemAvailable:\s+(\d+) kB)");
  uint64_t available_kb = 0;  // none, if it does not say
  static_cast<void>(
      RE2::PartialMatch(meminfo, *kAvailable, &available_kb));
  return static_cast<int>(WorkersFor(cpus, busy, available_kb));
}

int WorkersHere() {
  absl::StatusOr<std::string> loadavg = ReadFileToString("/proc/loadavg");
  LogIfFailed(loadavg, "the load, so one file is judged at a time");
  absl::StatusOr<std::string> meminfo = ReadFileToString("/proc/meminfo");
  LogIfFailed(meminfo, "the free memory, so one file is judged at a time");
  return WorkersOn(std::thread::hardware_concurrency(), loadavg.value_or(""),
                   meminfo.value_or(""));
}

Checkouts::Checkouts(groundrules::CommandRunner &runner, std::string_view tree,
                     std::span<const std::string> bazel,
                     std::string_view scratch,
                     absl::FunctionRef<void(std::string_view)> say)
    : runner_(&runner),
      tree_(tree),
      bazel_(bazel.begin(), bazel.end()),
      scratch_(scratch),
      say_(say) {}

Checkouts::~Checkouts() {
  auto say = [&](const absl::Status &status) {
    if (!status.ok()) say_(absl::StrCat("left behind: ", status));
  };
  // A directory that is gone is not left behind.
  auto remove = [&](const std::string &directory) {
    absl::Status removed = syscalls::rmdir(directory);
    if (!absl::IsNotFound(removed)) say(removed);
  };
  for (const Checkout &each : made_) {
    std::vector<std::string> expunge = each.bazel;
    expunge.insert(expunge.end(), {"clean", "--expunge"});
    say(Ask(*each.runner, expunge).status());
    say(Ask(*runner_, {"git", "worktree", "remove", "--force", each.tree})
            .status());
    remove(each.output_base);
  }
  if (!made_in_.empty()) remove(made_in_);
}

absl::Status Checkouts::Make(int count, const RunnerIn &runner_in) {
  ASSIGN_OR_RETURN(made_in_, syscalls::mkdtemp(
                                 absl::StrCat(scratch_, "/own_mistakes.XXXXXX")));
  for (int number = 1; number <= count; ++number) {
    std::string tree = absl::StrCat(made_in_, "/", number, ".tree");
    RETURN_IF_ERROR(
        Ask(*runner_, {"git", "worktree", "add", "--detach", tree, "HEAD"})
            .status());
    std::string output_base = absl::StrCat(made_in_, "/", number, ".base");
    std::vector<std::string> bazel = bazel_;
    bazel.push_back(absl::StrCat("--output_base=", output_base));
    // From here on it is removed, whatever comes.
    made_.push_back({.tree = tree,
                     .output_base = std::move(output_base),
                     .bazel = std::move(bazel),
                     .runner = runner_in(tree)});
    RETURN_IF_ERROR(CopySettings(*runner_, tree_, tree));
  }
  return absl::OkStatus();
}

}  // namespace bedrock
