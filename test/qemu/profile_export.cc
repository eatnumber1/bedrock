// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "test/qemu/profile_export.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/status.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/files.h"

namespace dcfs {
namespace {

// Tests and code that only tests use are left out: the report is of our code.
constexpr std::string_view kNotMeasured =
    "-ignore-filename-regex=(^|/)external/|_test\\.cc$|/testonly/";
constexpr uint64_t kFirstArtifact = uint64_t{1} << 31;

// Runs `argv`, whose first word is the program, and returns what `capture`
// asks for. A program that fails is an error, with what it printed.
absl::StatusOr<std::string> RunTool(const std::vector<std::string> &argv,
                                    Capture capture) {
  ASSIGN_OR_RETURN(ProgramRun ran, RunProgram(argv.front(), argv, capture));
  if (ran.wait_status != 0) {
    return InternalErrorBuilder()
           << argv.front() << " " << argv[1] << " failed (wait status "
           << ran.wait_status << ")"
           << (capture == Capture::kOutput ? absl::StrCat(": ", ran.output)
                                           : "");
  }
  return ran.output;
}

// The paths of the raw profiles of `directory`, in order.
absl::StatusOr<std::vector<std::string>> RawProfiles(
    const std::string &directory) {
  ASSIGN_OR_RETURN(std::vector<std::string> names, ListDirectory(directory));
  std::vector<std::string> profiles;
  for (const std::string &name : names) {
    if (name.ends_with(".profraw")) {
      profiles.push_back(absl::StrCat(directory, "/", name));
    }
  }
  absl::c_sort(profiles);
  return profiles;
}

// Names each profile that llvm-profdata cannot read, not only the first.
absl::Status CheckProfiles(const std::string &llvm_profdata,
                           const std::vector<std::string> &profiles) {
  int unreadable = 0;
  for (const std::string &profile : profiles) {
    absl::Status read =
        RunTool({llvm_profdata, "show", profile}, Capture::kOutput).status();
    if (read.ok()) continue;
    absl::FPrintF(stderr, "cov_collect: ERROR: unreadable profile %s: %s\n",
                  profile, read.ToString());
    ++unreadable;
  }
  if (unreadable == 0) return absl::OkStatus();
  return DataLossErrorBuilder() << unreadable << " unreadable profiles";
}

// Whether `count`, a count of an lcov line, is an artifact. What is no number
// is none that a report may hold either.
bool IsArtifact(std::string_view count) {
  uint64_t value = 0;
  return !absl::SimpleAtoi(count, &value) || value >= kFirstArtifact;
}

// What UnderflowArtifacts says of a `DA:LINE,COUNT` line's fields, or "".
std::string LineArtifact(std::string_view source, std::string_view fields) {
  std::vector<std::string_view> field = absl::StrSplit(fields, ',');
  if (field.size() < 2) return absl::StrCat(source, ": no count: DA:", fields);
  if (!IsArtifact(field[1])) return "";
  return absl::StrCat(source, ":", field[0], " line count ", field[1]);
}

// The same of a `BRDA:LINE,BLOCK,BRANCH,COUNT` line's; a count of `-` is a
// branch that was never reached.
std::string BranchArtifact(std::string_view source, std::string_view fields) {
  constexpr std::size_t kCount = 3;
  std::vector<std::string_view> field = absl::StrSplit(fields, ',');
  if (field.size() <= kCount) {
    return absl::StrCat(source, ": no count: BRDA:", fields);
  }
  if (field[kCount] == "-" || !IsArtifact(field[kCount])) return "";
  return absl::StrCat(source, ":", field[0], " branch ", field[1], ".",
                      field[2], " count ", field[kCount]);
}

}  // namespace

std::string NameSourcesInTree(std::string_view lcov) {
  std::string named;
  named.reserve(lcov.size());
  for (std::string_view line : absl::StrSplit(lcov, '\n')) {
    if (absl::ConsumePrefix(&line, "SF:/proc/self/cwd/")) named += "SF:";
    absl::StrAppend(&named, line, "\n");
  }
  // The split gives one piece more than there are line ends.
  named.pop_back();
  return named;
}

std::vector<std::string> UnderflowArtifacts(std::string_view lcov) {
  std::vector<std::string> artifacts;
  std::string_view source;
  for (std::string_view line : absl::StrSplit(lcov, '\n')) {
    std::string artifact;
    if (absl::ConsumePrefix(&line, "SF:")) {
      source = line;
    } else if (absl::ConsumePrefix(&line, "DA:")) {
      artifact = LineArtifact(source, line);
    } else if (absl::ConsumePrefix(&line, "BRDA:")) {
      artifact = BranchArtifact(source, line);
    }
    if (!artifact.empty()) artifacts.push_back(artifact);
  }
  return artifacts;
}

absl::Status ExportProfiles(const ProfileTools &tools,
                            const std::string &directory,
                            const std::vector<std::string> &objects,
                            const std::string &lcov) {
  ASSIGN_OR_RETURN(std::vector<std::string> profiles, RawProfiles(directory));
  if (profiles.empty()) {
    absl::FPrintF(stderr,
                  "cov_collect: no .profraw in %s (no instrumented binary "
                  "exited normally)\n",
                  directory);
    return WriteStringToFile(lcov, "");
  }
  RETURN_IF_ERROR(CheckProfiles(tools.llvm_profdata, profiles));

  std::string merged = absl::StrCat(directory, "/merged.profdata");
  std::vector<std::string> merge = {tools.llvm_profdata,  "merge", "-sparse",
                                    "--failure-mode=all", "-o",    merged};
  merge.insert(merge.end(), profiles.begin(), profiles.end());
  RETURN_IF_ERROR(RunTool(merge, Capture::kOutput).status());

  if (objects.empty()) {
    return InvalidArgumentErrorBuilder() << "no binary wrote the profiles";
  }
  std::vector<std::string> command = {tools.llvm_cov, "export", "-format=lcov",
                                      absl::StrCat("-instr-profile=", merged),
                                      std::string(kNotMeasured)};
  for (std::size_t index = 1; index < objects.size(); ++index) {
    command.push_back(absl::StrCat("-object=", objects[index]));
  }
  command.push_back(objects.front());
  // Its warnings go to our own stderr: only its stdout is the report.
  ASSIGN_OR_RETURN(std::string exported, RunTool(command, Capture::kStdout));
  std::string report = NameSourcesInTree(exported);
  RETURN_IF_ERROR(WriteStringToFile(lcov, report));

  std::vector<std::string> artifacts = UnderflowArtifacts(report);
  if (artifacts.empty()) return absl::OkStatus();
  absl::FPrintF(stderr,
                "cov_collect: ERROR: counts that are counter-underflow "
                "artifacts, not counts; the test fails rather than report "
                "them:\n");
  for (const std::string &artifact : artifacts) {
    absl::FPrintF(stderr, "%s\n", artifact);
  }
  return DataLossErrorBuilder() << artifacts.size() << " counts are artifacts";
}

}  // namespace dcfs
