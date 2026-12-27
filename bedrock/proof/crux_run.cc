// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/proof/crux_run.h"

#include <fcntl.h>
#include <stdlib.h>  // NOLINT(modernize-deprecated-headers): include-cleaner finds WIFSIGNALED here
#include <sys/resource.h>

#include <ctime>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/container/flat_hash_map.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_join.h"
#include "absl/time/time.h"
#include "bedrock/environment.h"
#include "bedrock/fd.h"
#include "bedrock/proof/verdict.h"
#include "bedrock/subprocess.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/files.h"

namespace bedrock {
namespace {

constexpr int kSignalled = 128;

int ShellStatus(int wait_status) {
  if (WIFSIGNALED(wait_status)) return kSignalled + WTERMSIG(wait_status);
  return WEXITSTATUS(wait_status);
}

// The time since some start, to measure with.
absl::StatusOr<absl::Duration> Uptime() {
  ASSIGN_OR_RETURN(struct timespec now,
                   // NOLINTNEXTLINE(misc-include-cleaner): <ctime> has it
                   syscalls::clock_gettime(CLOCK_MONOTONIC));
  return absl::DurationFromTimespec(now);
}

// Of the one child that this process has had.
std::string Measure(absl::Duration wall) {
  // NOLINTNEXTLINE(misc-include-cleaner): <sys/resource.h> declares it
  struct rusage usage = {};
  getrusage(RUSAGE_CHILDREN, &usage);
  return absl::StrFormat(
      "maxrss_kb %d user_s %.1f wall_s %.1f\n", usage.ru_maxrss,
      absl::ToDoubleSeconds(absl::DurationFromTimeval(usage.ru_utime)),
      absl::ToDoubleSeconds(wall));
}

}  // namespace

absl::StatusOr<CruxOutput> RunCrux(const CruxRun &run) {
  using Variables = absl::flat_hash_map<std::string, std::string>;
  ASSIGN_OR_RETURN(Variables variables, ReadEnvironment());
  std::vector<std::string> path;
  path.reserve(run.programs.size() + 1);
  for (std::string_view program : run.programs) {
    path.emplace_back(program.substr(0, program.rfind('/')));
  }
  if (auto callers = variables.find("PATH"); callers != variables.end()) {
    path.push_back(callers->second);
  }
  // crux-llvm starts its programs elsewhere.
  ASSIGN_OR_RETURN(std::string here, syscalls::getcwd());
  for (std::string &directory : path) {
    if (!directory.starts_with('/')) {
      directory = absl::StrCat(here, "/", directory);
    }
  }
  absl::Status scratch = MakeDirectory(run.scratch);
  if (!scratch.ok() && !absl::IsAlreadyExists(scratch)) return scratch;
  std::vector<std::pair<std::string, std::string>> environment = {
      {"PATH", absl::StrJoin(path, ":")},
      {"BLDDIR", run.scratch.starts_with('/')
                     ? run.scratch
                     : absl::StrCat(here, "/", run.scratch)},
      // crux-llvm writes characters that the C locale does not have.
      {"LC_ALL", "C.UTF-8"}};
  // The status that crux-llvm writes to its standard error stands after the
  // summary, not within a line of it.
  std::string errors_path = absl::StrCat(run.scratch, "/stderr");
  RETURN_IF_ERROR(WriteStringToFile(errors_path, ""));
  ASSIGN_OR_RETURN(FileDescriptor errors,
                   syscalls::open(errors_path, O_WRONLY | O_APPEND));

  ASSIGN_OR_RETURN(absl::Duration start, Uptime());
  ASSIGN_OR_RETURN(ProgramRun ended,
                   RunProgram(run.argv.front(), run.argv, Capture::kStdout,
                              {.environment = environment,
                               .limit = run.limit,
                               .error_output = &errors}));
  ASSIGN_OR_RETURN(absl::Duration end, Uptime());
  CruxOutput output = {.text = std::move(ended.output),
                       .measure = Measure(end - start),
                       .status = ShellStatus(ended.wait_status)};
  if (!output.text.empty() && !output.text.ends_with('\n')) output.text += '\n';
  ASSIGN_OR_RETURN(std::string said, ReadFileToString(errors_path));
  absl::StrAppend(&output.text, said, "exit ", output.status, "\n");
  if (run.keep.has_value()) {
    output.text = KeepScanned(output.text, *run.keep);
  }
  return output;
}

}  // namespace bedrock
