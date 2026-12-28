// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// guest_run --disk-mb=N --out=NAME=FILE... -- PROGRAM ARG...: the program of
// guest_run.bzl's action. Runs PROGRAM, which boots a guest, with an empty disk
// of N MiB whose path stands for each ARG that is {out-disk}; then writes the
// guest's /out/NAME, which it left on that disk, to FILE. The guest's console
// is printed if the run fails. Exits 0, or 1 having said why. Without both
// options PROGRAM gets no disk, and what it writes is its own affair
// (guest_snapshot.bzl).
#include <sys/types.h>

#include <cstddef>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/cleanup/cleanup.h"
#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/files.h"
#include "test/qemu/guest_files.h"

namespace dcfs {
namespace {

constexpr std::string_view kDiskArgument = "{out-disk}";
constexpr off_t kMebibyte = off_t{1} << 20;

struct Options {
  off_t disk_mb = 0;
  absl::btree_map<std::string, std::string> outs;
  std::vector<std::string> command;
};

absl::StatusOr<Options> ParseArguments(std::span<const std::string> arguments) {
  Options options;
  for (size_t i = 0; i < arguments.size(); ++i) {
    std::string_view argument = arguments[i];
    if (argument == "--") {
      std::span<const std::string> command = arguments.subspan(i + 1);
      options.command.assign(command.begin(), command.end());
      break;
    }
    if (absl::ConsumePrefix(&argument, "--disk-mb=")) {
      if (!absl::SimpleAtoi(argument, &options.disk_mb)) {
        return InvalidArgumentErrorBuilder() << "not a number: " << argument;
      }
    } else if (absl::ConsumePrefix(&argument, "--out=")) {
      std::pair<std::string, std::string> out =
          absl::StrSplit(argument, absl::MaxSplits('=', 1));
      options.outs.insert(std::move(out));
    } else {
      return InvalidArgumentErrorBuilder() << "unknown argument " << argument;
    }
  }
  if ((options.disk_mb > 0) == options.outs.empty() ||
      options.command.empty()) {
    return InvalidArgumentErrorBuilder()
           << "want --disk-mb and an --out, or neither, and, after --, a "
              "program";
  }
  return options;
}

absl::Status Run(Options options) {
  ASSIGN_OR_RETURN(std::string directory,
                   MakeTempDirectory("/tmp", "guest-run-"));
  absl::Cleanup remove = [&] { RemoveAll(directory); };
  std::string logs = absl::StrCat(directory, "/logs");
  RETURN_IF_ERROR(MakeDirectory(logs));
  std::string disk = absl::StrCat(directory, "/out.img");
  if (!options.outs.empty()) {
    RETURN_IF_ERROR(WriteStringToFile(disk, ""));
    RETURN_IF_ERROR(BackingTruncate(disk, options.disk_mb * kMebibyte));
  }
  for (std::string &argument : options.command) {
    if (argument == kDiskArgument) argument = disk;
  }
  // The names that run_qemu, which boots tests, has for its directories.
  std::vector<std::pair<std::string, std::string>> environment = {
      {"TEST_TMPDIR", directory}, {"TEST_UNDECLARED_OUTPUTS_DIR", logs}};
  ASSIGN_OR_RETURN(
      ProgramRun run,
      RunProgram(options.command[0], options.command, Capture::kOutput,
                 {.environment = environment, .die_with_caller = true}));
  if (run.wait_status != 0) {
    absl::FPrintF(stderr, "%s", run.output);
    return InternalErrorBuilder() << "the guest failed; its console is above";
  }
  if (options.outs.empty()) return absl::OkStatus();
  ASSIGN_OR_RETURN(std::string tar, ReadFileToString(disk));
  absl::btree_set<std::string> names;
  for (const auto &[name, file] : options.outs) names.insert(name);
  ASSIGN_OR_RETURN(auto outputs, GuestOutputs(tar, names));
  for (const auto &[name, contents] : outputs) {
    RETURN_IF_ERROR(WriteStringToFile(options.outs[name], contents));
  }
  return absl::OkStatus();
}

}  // namespace
}  // namespace dcfs

int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> arguments =
      dcfs::SpanOf(argv, static_cast<size_t>(argc)).subspan(1);
  absl::StatusOr<dcfs::Options> options = dcfs::ParseArguments(
      std::vector<std::string>(arguments.begin(), arguments.end()));
  absl::Status status =
      options.ok() ? dcfs::Run(*std::move(options)) : options.status();
  if (!status.ok()) {
    absl::FPrintF(stderr, "guest_run: %s\n", status.ToString());
    return 1;
  }
  return 0;
}
