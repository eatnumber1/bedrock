// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Refuses the new test cases of --base..HEAD that may repeat another case
// (new_tests.h, README.md), in the checkout that
// `bazel run` was started in. The words are Bazel and its startup options.
//
// The exit code is 0 if it refuses none, 3 if it refuses one, and 2 if it could
// not say.
#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/flags/flag.h"
#include "absl/flags/parse.h"
#include "absl/flags/usage.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_join.h"
#include "bedrock/environment.h"
#include "bedrock/status.h"
#include "tools/own_mistakes/checkouts.h"
#include "tools/own_mistakes/new_tests.h"
#include "weakens/process_runner.h"

namespace {

absl::StatusOr<int> Judge(const std::string &base,
                          std::vector<std::string> bazel, int workers,
                          int jobs) {
  auto environment = bedrock::ReadEnvironment();
  // Copies: looking up a name that is not there adds it, which may move the
  // others.
  std::string tree = environment["BUILD_WORKSPACE_DIRECTORY"];
  std::string path = environment["PATH"];
  std::string scratch = environment["TMPDIR"];
  // With none, every file of the range would be gone, and no case new.
  if (tree.empty()) {
    return bedrock::FailedPreconditionErrorBuilder()
           << "BUILD_WORKSPACE_DIRECTORY is not set: start it with `bazel run`";
  }
  if (bazel.empty()) bazel = {"bazel"};
  groundrules::ProcessRunner runner(path, tree);
  if (workers == 0) {
    workers = bedrock::WorkersHere();
    absl::PrintF("judging up to %d test files at once\n", workers);
  }
  std::vector<std::string> unjudged;
  bedrock::NewTestsOptions options = {
      .tree = tree,
      .base = base,
      .bazel = bazel,
      .workers = workers,
      .jobs = jobs,
      .runner_in = [&](const std::string &other) {
        return std::make_unique<groundrules::ProcessRunner>(path, other);
      }};
  if (!scratch.empty()) options.scratch = scratch;
  ASSIGN_OR_RETURN(std::vector<bedrock::Unproven> unproven,
                   bedrock::FindUnproven(
                       runner, options,
                       [](std::string_view line) {
                         absl::PrintF("%s\n", line);
                         static_cast<void>(std::fflush(stdout));
                       },
                       &unjudged));
  // chosen: enough to know where to look.
  constexpr size_t kMostNamed = 5;
  for (bedrock::Unproven &each : unproven) {
    size_t others = each.others.size();
    each.others.resize(std::min(others, kMostNamed));
    std::string what;
    if (each.unseen) {
      what =
          "fails, is skipped or does not run with no mistake planted, so none "
          "says what it catches; fix: have it run and pass so";
    } else if (each.caught == 0) {
      what = absl::StrFormat(
          "caught none of %d planted mistakes; fix: merge it into another "
          "case, delete it if a proof catches the same",
          each.planted);
    } else {
      what = absl::StrFormat(
          "caught %d of %d planted mistakes, and none that these miss (%d): "
          "%s; fix: merge it into another case, delete it if a proof catches "
          "the same",
          each.caught, each.planted, others, absl::StrJoin(each.others, " "));
    }
    std::string kernel;
    if (!each.unseen && each.caught == 0) {
      kernel = absl::StrFormat(
          "; a case that pins what the kernel does takes `Catches: %s pins "
          "the kernel's `FILE:FUNCTION` (Linux vVERSION)` instead",
          each.test);
    }
    absl::PrintF(
        "%s of %s %s, or name a mistake that it alone catches, in the last "
        "paragraph of the commit's message: "
        "`Catches: %s in FILE: `OLD` becomes `NEW`; kind: WHAT`%s; see "
        "docs/rules/style/test-each-behaviour-one-way.md\n",
        each.test, each.target, what, each.test, kernel);
  }
  // Last, as one among the steps of a run that passes is easy to miss.
  if (!unjudged.empty()) {
    absl::PrintF(
        "new cases not judged, for what the tree says of them: %d\n  %s\n",
        unjudged.size(), absl::StrJoin(unjudged, "\n  "));
  }
  // chosen: neither that of a failure, 2, nor that of a crash.
  constexpr int kRefused = 3;
  return unproven.empty() ? 0 : kRefused;
}

constexpr std::string_view kWorkersHelp =
    "How many test files are judged at once, each by a Bazel server of its own; "
    "0 for as many as the machine has room for (workers/workers.h).";
constexpr std::string_view kJobsHelp =
    "The --jobs that the workers ask for together, if there is more than one: "
    "64 is what --config=remote asks for alone.";

}  // namespace

// NOLINTBEGIN(misc-use-internal-linkage): the flag objects ABSL_FLAG defines
// are looked up by name from other translation units
// (absl::FindCommandLineFlag).
ABSL_FLAG(std::string, base, "origin/main", "The commit before the range.");
ABSL_FLAG(int, workers, 0, kWorkersHelp);
ABSL_FLAG(int, jobs, bedrock::kJobs, kJobsHelp);
// NOLINTEND(misc-use-internal-linkage)

// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc can escape.
int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  absl::SetProgramUsageMessage(
      "usage: own_mistakes [--base=COMMIT] [--workers=N] [--jobs=N] "
      "[-- BAZEL...]\n");
  std::vector<std::string> bazel;
  for (std::string_view word : absl::ParseCommandLine(argc, argv)) {
    bazel.emplace_back(word);
  }
  // The first is the program's own name.
  bazel.erase(bazel.begin());
  absl::StatusOr<int> code =
      Judge(absl::GetFlag(FLAGS_base), std::move(bazel),
            absl::GetFlag(FLAGS_workers), absl::GetFlag(FLAGS_jobs));
  if (!code.ok()) {
    absl::FPrintF(stderr, "own_mistakes: %s\n", code.status().ToString());
    return 2;
  }
  return *code;
}
