// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The test-weakening check of a range of commits (weakens.h):
//
//   weakens_tool --base=REV --last=REV [--config=PATH] [--message_file=FILE]
//       [--workspace=DIR]
//
// It judges what --last has and --base has not, each commit with its own
// message; with --message_file, the whole range as the one commit that a
// squash merge makes of it, with that message. --first=REV in place of --base
// names the range by its first commit. --config is the project's config file
// (weakens_config.h) by its path in the repository.
//
// It also refuses a range that adds a test which does not say why it is no
// proof (new_tests.h).
//
// It prints a report. The exit code is 0 for an accepted range and 3 for a
// refused one. 2 (usage, or the check could not be made) and 1 (a flag Abseil
// does not know) mean there is no verdict.

// include-cleaner attributes CLOCK_REALTIME to this header, not <ctime>.
#include <bits/time.h>
#include <fcntl.h>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/flags/flag.h"
#include "absl/flags/parse.h"
#include "absl/flags/usage.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "absl/time/time.h"
#include "bedrock/fd.h"
#include "bedrock/subprocess.h"
#include "bedrock/syscalls.h"
#include "groundrules/refusal.h"
#include "weakens/new_tests.h"
#include "weakens/process_runner.h"
#include "weakens/weakens.h"

// NOLINTBEGIN(misc-use-internal-linkage): the flag objects ABSL_FLAG defines
// are looked up by name from other translation units
// (absl::FindCommandLineFlag).
ABSL_FLAG(std::string, first, "", "The slice's first commit (included).");
ABSL_FLAG(std::string, base, "",
          "In place of --first: judge what --last has and this has not.");
ABSL_FLAG(std::string, last, "", "The slice's last commit.");
ABSL_FLAG(std::string, config, "",
          "The project's config file, by its path in the repository.");
ABSL_FLAG(std::string, message_file, "",
          "Judge the slice as one commit with the message in this file.");
ABSL_FLAG(std::string, workspace, "",
          "The checkout to work in (default: $BUILD_WORKSPACE_DIRECTORY, "
          "which `bazel run` sets, else the current directory).");
// NOLINTEND(misc-use-internal-linkage)

namespace {

constexpr char kUsage[] =
    "usage: weakens_tool --base=REV|--first=REV --last=REV [--config=PATH] "
    "[--message_file=FILE] [--workspace=DIR]\n";

// The value of `name` in this process's own environment, read from
// /proc/self/environ rather than getenv, which the style checks refuse
// (char_pointer_string and concurrency-mt-unsafe).
absl::StatusOr<std::string> EnvValue(std::string_view name) {
  ASSIGN_OR_RETURN(bedrock::FileDescriptor fd,
                   bedrock::syscalls::open("/proc/self/environ", O_RDONLY));
  ASSIGN_OR_RETURN(std::string text, bedrock::ReadAll(fd));
  for (std::string_view entry : absl::StrSplit(text, '\0', absl::SkipEmpty())) {
    if (absl::ConsumePrefix(&entry, name) && absl::ConsumePrefix(&entry, "=")) {
      return std::string(entry);
    }
  }
  return std::string();
}

// The message in the file `path`, written today.
absl::StatusOr<groundrules::WeakensMessage> MessageIn(const std::string &path) {
  ASSIGN_OR_RETURN(bedrock::FileDescriptor fd,
                   bedrock::syscalls::open(path, O_RDONLY));
  ASSIGN_OR_RETURN(std::string text, bedrock::ReadAll(fd));
  ASSIGN_OR_RETURN(auto now, bedrock::syscalls::clock_gettime(CLOCK_REALTIME));
  return groundrules::WeakensMessage{
      .text = std::move(text),
      .date = absl::FormatTime("%Y-%m-%d", absl::TimeFromTimespec(now),
                               absl::LocalTimeZone())};
}

// The exit code when the check could not be made: the reason on standard
// error, and no verdict (2).
int NoVerdict(const absl::Status &status) {
  absl::FPrintF(stderr, "weakens_tool: %s\n", status.ToString().c_str());
  return 2;
}

}  // namespace

// The standard library throws only on allocation failure, which this tool does
// not handle (no catch).
// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc can escape.
int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  absl::SetProgramUsageMessage(kUsage);
  if (absl::ParseCommandLine(argc, argv).size() > 1) {
    absl::FPrintF(stderr, "%s", kUsage);
    return 2;
  }
  std::string workspace = absl::GetFlag(FLAGS_workspace);
  if (workspace.empty()) {
    absl::StatusOr<std::string> env_workspace =
        EnvValue("BUILD_WORKSPACE_DIRECTORY");
    if (!env_workspace.ok()) return NoVerdict(env_workspace.status());
    workspace = std::move(*env_workspace);
  }
  if (!workspace.empty()) {
    if (absl::Status moved = bedrock::syscalls::chdir(workspace); !moved.ok()) {
      absl::FPrintF(stderr, "weakens_tool: %s\n",
                    absl::StrCat(workspace, ": ", moved.ToString()).c_str());
      return 2;
    }
  }
  absl::StatusOr<std::string> path = EnvValue("PATH");
  if (!path.ok()) return NoVerdict(path.status());
  groundrules::ProcessRunner runner(std::move(*path));
  groundrules::WeakensOptions options = {
      .first = absl::GetFlag(FLAGS_first),
      .base = absl::GetFlag(FLAGS_base),
      .last = absl::GetFlag(FLAGS_last),
      .config_path = absl::GetFlag(FLAGS_config)};
  if (std::string file = absl::GetFlag(FLAGS_message_file); !file.empty()) {
    absl::StatusOr<groundrules::WeakensMessage> message = MessageIn(file);
    if (!message.ok()) return NoVerdict(message.status());
    options.message = *std::move(message);
  }
  absl::StatusOr<groundrules::WeakensReport> report =
      groundrules::CheckWeakens(runner, options);
  if (!report.ok()) return NoVerdict(report.status());
  absl::StatusOr<std::vector<groundrules::Refusal>> new_tests =
      groundrules::CheckNewTests(runner, options.first, options.base,
                                 options.last);
  if (!new_tests.ok()) return NoVerdict(new_tests.status());
  absl::PrintF("%s%s", groundrules::FormatWeakensReport(*report),
               groundrules::Report(*new_tests));
  return report->Accepted() && new_tests->empty()
             ? 0
             : groundrules::kWeakensRejected;
}
