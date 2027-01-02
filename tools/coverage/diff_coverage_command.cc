// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/coverage/diff_coverage_command.h"

#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/container/flat_hash_map.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_split.h"
#include "bedrock/environment.h"
#include "bedrock/status.h"
#include "bedrock/whole_file.h"
#include "tools/coverage/coverage_floor.h"
#include "tools/coverage/diff_coverage.h"
#include "tools/coverage/git_range.h"

namespace bedrock {
namespace {

struct Options {
  GitRange range = {.base = "", .head = "HEAD"};
  std::string lcov;
  std::string floor;
  std::string workspace;
  DiffCoverageRules rules;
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
      return InvalidArgumentErrorBuilder() << "no such option: " << argument;
    }
  }
  if (options.range.base.empty() || options.lcov.empty() ||
      options.rules.prefixes.empty()) {
    return InvalidArgumentErrorBuilder()
           << "--base=REV, --lcov=REPORT and a --prefix=DIRECTORY/ are needed";
  }
  for (std::string_view revision : {options.range.base, options.range.head}) {
    if (revision.starts_with('-')) {
      return InvalidArgumentErrorBuilder()
             << "a revision cannot start with -: " << revision;
    }
  }
  return options;
}

// The files that the lists of the project named, before the range, as measured
// by no test. A range may take a file out of a list and its functions to
// another file. It changes no list outside of the workspace.
absl::StatusOr<std::vector<std::string>> UnmeasuredBefore(
    const Options &options, Git git) {
  std::vector<std::string> names;
  const std::string &exemptions_file = options.rules.exemptions_file;
  if (!options.floor.empty() && !options.floor.starts_with('/')) {
    ASSIGN_OR_RETURN(std::string floor,
                     TextBefore(options.range, options.floor, git));
    ASSIGN_OR_RETURN(FloorNames in_floor, NamesInFloor(floor));
    names = std::move(in_floor.unmeasured);
  }
  if (!exemptions_file.empty() && !exemptions_file.starts_with('/')) {
    ASSIGN_OR_RETURN(std::string document,
                     TextBefore(options.range, exemptions_file, git));
    if (document.empty()) return names;
    ASSIGN_OR_RETURN(std::vector<Exemption> exemptions,
                     ParseExemptions(document),
                     _ << "in " << exemptions_file << " before the range");
    for (std::string &file : FilesWithNoRecord(exemptions)) {
      names.push_back(std::move(file));
    }
  }
  return names;
}

absl::StatusOr<DiffCoverageVerdict> Check(
    std::span<const std::string> arguments) {
  ASSIGN_OR_RETURN(Options options, ParseOptions(arguments));
  using Environment = absl::flat_hash_map<std::string, std::string>;
  Environment environment = ReadEnvironment();
  if (options.workspace.empty()) {
    options.workspace = environment["BUILD_WORKSPACE_DIRECTORY"];
  }
  if (options.workspace.empty()) {
    return InvalidArgumentErrorBuilder()
           << "no workspace: run it with `bazel run`, which sets "
              "BUILD_WORKSPACE_DIRECTORY, or give --workspace=DIR";
  }
  auto read = [&](std::string_view path) {
    return ReadFileToString(path.starts_with('/')
                                ? std::string(path)
                                : absl::StrCat(options.workspace, "/", path));
  };
  ASSIGN_OR_RETURN(std::string lcov, read(options.lcov));
  ASSIGN_OR_RETURN(CoverageReport report, ParseCoverageReport(lcov));
  DiffCoverageRules &rules = options.rules;
  if (!options.floor.empty()) {
    ASSIGN_OR_RETURN(std::string floor, read(options.floor));
    ASSIGN_OR_RETURN(FloorNames names, NamesInFloor(floor));
    rules.unmeasured.insert(rules.unmeasured.end(), names.unmeasured.begin(),
                            names.unmeasured.end());
    rules.racy = std::move(names.racy);
  }
  if (!rules.exemptions_file.empty()) {
    ASSIGN_OR_RETURN(std::string document, read(rules.exemptions_file));
    ASSIGN_OR_RETURN(rules.exemptions, ParseExemptions(document),
                     _ << "in " << rules.exemptions_file);
  }
  auto git = [&](const std::vector<std::string> &command) {
    return RunGit(options.workspace, environment["PATH"], command);
  };
  ASSIGN_OR_RETURN(ChangedLines changed,
                   ChangedLinesOfRange(options.range, git));
  ASSIGN_OR_RETURN(rules.moved, MovedFunctionsOfRange(options.range, git));
  if (!rules.moved.empty()) {
    ASSIGN_OR_RETURN(rules.unmeasured_before, UnmeasuredBefore(options, git));
  }
  return JudgeDiffCoverage(changed, report, rules);
}

}  // namespace

int DiffCoverageCommand(std::span<const std::string> arguments) {
  absl::StatusOr<DiffCoverageVerdict> verdict = Check(arguments);
  if (!verdict.ok()) {
    absl::FPrintF(stderr, "diff_coverage: %s\n", verdict.status().ToString());
    return 2;
  }
  absl::PrintF("%s", verdict->report);
  return verdict->passed ? 0 : 1;
}

}  // namespace bedrock
