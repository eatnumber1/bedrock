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
#include "tools/redundant_tests/new_tests.h"
#include "weakens/process_runner.h"

namespace {

// Prints what is wrong with the Catches line that `each` is refused for, if it
// is refused for one.
bool PrintedOfItsLine(const bedrock::Unproven &each) {
  if (!each.untried.empty()) {
    absl::PrintF(
        "the Catches line of %s is not tried, as %s; see "
        "docs/rules/style/test-each-behaviour-one-way.md\n",
        each.test, each.untried);
    return true;
  }
  if (each.does_not_compile) {
    absl::PrintF(
        "the mistake of the Catches line of %s does not compile: %s; fix: name "
        "one that compiles, or drop the line; see "
        "docs/rules/style/test-each-behaviour-one-way.md\n",
        each.test, each.untrue);
    return true;
  }
  if (each.untrue.empty()) return false;
  absl::PrintF(
      "%s of %s %s; fix: name a mistake of which that is so, or drop the "
      "line; see docs/rules/style/test-each-behaviour-one-way.md\n",
      each.test, each.target, each.untrue);
  return true;
}

absl::StatusOr<int> Judge(const std::string &base,
                          std::vector<std::string> bazel) {
  auto environment = bedrock::ReadEnvironment();
  // Copies: looking up a name that is not there adds it, which may move the
  // others.
  std::string tree = environment["BUILD_WORKSPACE_DIRECTORY"];
  std::string path = environment["PATH"];
  // With none, every file of the range would be gone, and no case new.
  if (tree.empty()) {
    return bedrock::FailedPreconditionErrorBuilder()
           << "BUILD_WORKSPACE_DIRECTORY is not set: start it with `bazel run`";
  }
  if (bazel.empty()) bazel = {"bazel"};
  groundrules::ProcessRunner runner(path, tree);
  std::vector<std::string> unjudged;
  ASSIGN_OR_RETURN(std::vector<bedrock::Unproven> unproven,
                   bedrock::FindUnproven(
                       runner, {.tree = tree, .base = base, .bazel = bazel},
                       [](std::string_view line) {
                         absl::PrintF("%s\n", line);
                         static_cast<void>(std::fflush(stdout));
                       },
                       &unjudged));
  // chosen: enough to know where to look.
  constexpr size_t kMostNamed = 5;
  for (bedrock::Unproven &each : unproven) {
    if (PrintedOfItsLine(each)) continue;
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
    if (!each.unseen && !each.caught_own) {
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

}  // namespace

// NOLINTBEGIN(misc-use-internal-linkage): the flag objects ABSL_FLAG defines
// are looked up by name from other translation units
// (absl::FindCommandLineFlag).
ABSL_FLAG(std::string, base, "origin/main", "The commit before the range.");
// NOLINTEND(misc-use-internal-linkage)

// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc can escape.
int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  absl::SetProgramUsageMessage(
      "usage: redundant_tests [--base=COMMIT] [-- BAZEL...]\n");
  std::vector<std::string> bazel;
  for (std::string_view word : absl::ParseCommandLine(argc, argv)) {
    bazel.emplace_back(word);
  }
  // The first is the program's own name.
  bazel.erase(bazel.begin());
  absl::StatusOr<int> code = Judge(absl::GetFlag(FLAGS_base), std::move(bazel));
  if (!code.ok()) {
    absl::FPrintF(stderr, "redundant_tests: %s\n", code.status().ToString());
    return 2;
  }
  return *code;
}
