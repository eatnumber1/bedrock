// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// diff_coverage --base=REV --lcov=REPORT --prefix=DIRECTORY/...: fails if the
// commits of REV..HEAD add or change a line or a branch that no test runs
// (diff_coverage.h). The README has the other options. A path is one of the
// workspace, or absolute.
//
// It writes nothing, so the tree it checks can be read-only. It exits with 1
// for a line that is uncovered, and with 2 if there is no verdict.
#include <cstddef>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/nullability.h"
#include "absl/container/flat_hash_map.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_split.h"
#include "bedrock/environment.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/whole_file.h"
#include "tools/coverage/coverage_floor.h"
#include "tools/coverage/diff_coverage.h"
#include "tools/coverage/git_range.h"

namespace {

struct Options {
  bedrock::GitRange range = {.base = "", .head = "HEAD"};
  std::string lcov;
  std::string floor;
  std::string workspace;
  bedrock::DiffCoverageRules rules;
};

absl::StatusOr<Options> ParseOptions(std::span<const std::string> arguments) {
  Options options;
  std::pair<std::string_view, std::string *> single[] = {
      {"--base", &options.range.base},
      {"--head", &options.range.head},
      {"--namespace", &options.range.outer_namespace},
      {"--lcov", &options.lcov},
      {"--floor", &options.floor},
      {"--exemptions", &options.rules.exemptions_file},
      {"--workspace", &options.workspace},
  };
  std::pair<std::string_view, std::vector<std::string> *> repeated[] = {
      {"--prefix", &options.rules.prefixes},
      {"--unmeasured", &options.rules.unmeasured},
  };
  for (std::string_view argument : arguments) {
    std::pair<std::string_view, std::string> parts =
        absl::StrSplit(argument, absl::MaxSplits('=', 1));
    auto is_it = [&](const auto &option) {
      return option.first == parts.first;
    };
    if (const auto *one = absl::c_find_if(single, is_it);
        one != std::end(single)) {
      *one->second = parts.second;
    } else if (const auto *each = absl::c_find_if(repeated, is_it);
               each != std::end(repeated)) {
      each->second->push_back(parts.second);
    } else {
      return bedrock::InvalidArgumentErrorBuilder()
             << "no such option: " << argument;
    }
  }
  if (options.range.base.empty() || options.lcov.empty() ||
      options.rules.prefixes.empty()) {
    return bedrock::InvalidArgumentErrorBuilder()
           << "--base=REV, --lcov=REPORT and a --prefix=DIRECTORY/ are needed";
  }
  for (std::string_view revision : {options.range.base, options.range.head}) {
    if (revision.starts_with('-')) {
      return bedrock::InvalidArgumentErrorBuilder()
             << "a revision cannot start with -: " << revision;
    }
  }
  return options;
}

absl::StatusOr<bedrock::DiffCoverageVerdict> Check(
    std::span<const std::string> arguments) {
  ASSIGN_OR_RETURN(Options options, ParseOptions(arguments));
  using Environment = absl::flat_hash_map<std::string, std::string>;
  ASSIGN_OR_RETURN(Environment environment, bedrock::ReadEnvironment());
  if (options.workspace.empty()) {
    options.workspace = environment["BUILD_WORKSPACE_DIRECTORY"];
  }
  if (options.workspace.empty()) {
    return bedrock::InvalidArgumentErrorBuilder()
           << "no workspace: run it with `bazel run`, which sets "
              "BUILD_WORKSPACE_DIRECTORY, or give --workspace=DIR";
  }
  auto read = [&](std::string_view path) {
    return bedrock::ReadFileToString(
        path.starts_with('/') ? std::string(path)
                              : absl::StrCat(options.workspace, "/", path));
  };
  ASSIGN_OR_RETURN(std::string lcov, read(options.lcov));
  ASSIGN_OR_RETURN(bedrock::CoverageReport report,
                   bedrock::ParseCoverageReport(lcov));
  bedrock::DiffCoverageRules &rules = options.rules;
  if (!options.floor.empty()) {
    ASSIGN_OR_RETURN(std::string floor, read(options.floor));
    ASSIGN_OR_RETURN(std::vector<std::string> names,
                     bedrock::UnmeasuredNames(floor));
    rules.unmeasured.insert(rules.unmeasured.end(), names.begin(), names.end());
  }
  if (!rules.exemptions_file.empty()) {
    ASSIGN_OR_RETURN(std::string document, read(rules.exemptions_file));
    ASSIGN_OR_RETURN(rules.exemptions, bedrock::ParseExemptions(document),
                     _ << "in " << rules.exemptions_file);
  }
  ASSIGN_OR_RETURN(
      bedrock::ChangedLines changed,
      bedrock::ChangedLinesOfRange(
          options.range, [&](const std::vector<std::string> &command) {
            return bedrock::RunGit(options.workspace, environment["PATH"],
                                   command);
          }));
  return bedrock::JudgeDiffCoverage(changed, report, rules);
}

}  // namespace

// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc can escape.
int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> argv_span =
      bedrock::SpanOf(argv, static_cast<size_t>(argc)).subspan(1);
  std::vector<std::string> arguments(argv_span.begin(), argv_span.end());
  absl::StatusOr<bedrock::DiffCoverageVerdict> verdict = Check(arguments);
  if (!verdict.ok()) {
    absl::FPrintF(stderr, "diff_coverage: %s\n", verdict.status().ToString());
    return 2;
  }
  absl::PrintF("%s", verdict->report);
  return verdict->passed ? 0 : 1;
}
