// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/test_similarity/case_runs.h"

#include <stdlib.h>  // NOLINT(modernize-deprecated-headers): include-cleaner finds WEXITSTATUS here

#include <atomic>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/container/fixed_array.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/fd.h"
#include "bedrock/status.h"
#include "bedrock/subprocess.h"
#include "bedrock/thread.h"
#include "bedrock/whole_file.h"
#include "tools/test_similarity/reached_code.h"

namespace bedrock {
namespace {

using Environment = std::vector<std::pair<std::string, std::string>>;

bool Passed(const ProgramRun &run) {
  return WIFEXITED(run.wait_status) && WEXITSTATUS(run.wait_status) == 0;
}

// The standard output of a program that must succeed.
absl::StatusOr<std::string> OutputOf(const std::vector<std::string> &argv,
                                     const Environment &environment = {}) {
  ASSIGN_OR_RETURN(ProgramRun run, RunProgram(argv[0], argv, Capture::kStdout,
                                              {.environment = environment}));
  if (!Passed(run)) {
    return InternalErrorBuilder() << argv[0] << " failed";
  }
  return std::move(run.output);
}

// What the case `name` ran, or none if it did not pass. Its files are in
// `directory`, which it makes.
absl::StatusOr<std::optional<ReachedCode>> RunCase(
    const CaseSetting &setting, std::string_view name,
    const std::string &directory, std::span<const std::string> prefixes) {
  RETURN_IF_ERROR(MakeDirectory(directory));
  std::string raw = absl::StrCat(directory, "/case.profraw");
  std::string merged = absl::StrCat(directory, "/case.profdata");
  Environment environment = {{"LLVM_PROFILE_FILE", raw},
                             {"TEST_TMPDIR", directory}};
  std::vector<std::string> argv = {setting.program,
                                   absl::StrCat("--gtest_filter=", name)};
  ASSIGN_OR_RETURN(ProgramRun run, RunProgram(argv[0], argv, Capture::kOutput,
                                              {.environment = environment}));
  if (!Passed(run)) return std::nullopt;
  RETURN_IF_ERROR(
      OutputOf({setting.llvm_profdata, "merge", "-o", merged, raw}).status());
  ASSIGN_OR_RETURN(
      std::string lcov,
      OutputOf({setting.llvm_cov, "export", "--format=lcov", "--skip-functions",
                "--skip-branches", absl::StrCat("--instr-profile=", merged),
                setting.program}));
  // Megabytes for each case.
  RETURN_IF_ERROR(BackingUnlinkat(DirFd::kCwd, raw, 0));
  RETURN_IF_ERROR(BackingUnlinkat(DirFd::kCwd, merged, 0));
  return ParseReachedCode(lcov, prefixes, Points::kTimes);
}

}  // namespace

std::vector<std::string> ParseCaseList(std::string_view list) {
  std::vector<std::string> cases;
  std::string_view suite;
  for (std::string_view line : absl::StrSplit(list, '\n')) {
    // What follows is the value of a parameter.
    std::string_view name = absl::StripSuffix(
        std::vector<std::string_view>(absl::StrSplit(line, "  # "))[0], " ");
    if (absl::ConsumePrefix(&name, "  ")) {
      if (suite.empty() || absl::StrContains(suite, "DISABLED_") ||
          absl::StrContains(name, "DISABLED_")) {
        continue;
      }
      cases.push_back(absl::StrCat(suite, name));
    } else {
      suite = absl::EndsWith(name, ".") ? name : "";
    }
  }
  return cases;
}

absl::StatusOr<CaseRuns> RunCases(const CaseSetting &setting,
                                  std::span<const std::string> prefixes,
                                  size_t least) {
  std::string listing = absl::StrCat(setting.scratch, "/list.profraw");
  ASSIGN_OR_RETURN(std::string list,
                   OutputOf({setting.program, "--gtest_list_tests"},
                            {{"LLVM_PROFILE_FILE", listing}}));
  std::vector<std::string> cases = ParseCaseList(list);
  absl::FixedArray<absl::StatusOr<std::optional<ReachedCode>>> results(
      cases.size(), std::nullopt);
  std::atomic<size_t> next = 0;
  auto work = [&] {
    for (size_t at = next++; at < cases.size(); at = next++) {
      results[at] = RunCase(setting, cases[at],
                            absl::StrCat(setting.scratch, "/", at), prefixes);
    }
  };
  {
    std::vector<Thread> threads;
    for (int job = 0; job < setting.jobs; ++job) {
      ASSIGN_OR_RETURN(Thread thread, Thread::Start({.name = "case"}, work));
      threads.push_back(std::move(thread));
    }
  }
  CaseRuns runs;
  for (size_t at = 0; at < cases.size(); ++at) {
    ASSIGN_OR_RETURN(std::optional<ReachedCode> code, std::move(results[at]));
    if (!code.has_value()) {
      runs.failed.push_back(cases[at]);
    } else if (code->size() >= least) {
      runs.reached[cases[at]] = *std::move(code);
    }
  }
  return runs;
}

}  // namespace bedrock
