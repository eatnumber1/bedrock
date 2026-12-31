// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// Z3 with an option that crux-llvm has none for, in a run of it (crux_run.h).
// crux-llvm starts a program named z3. This is that program: it becomes the Z3
// that the file crux_run_z3 beside it names, with the file crux_run_z3_option
// before the arguments it was given.
//
// The proofs run this from @proof_runner, bedrock at a fixed commit: for a
// change here to reach them, move that pin (MODULE.bazel).
#include <cstddef>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/container/flat_hash_map.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_split.h"
#include "bedrock/environment.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/syscalls.h"
#include "bedrock/syscalls_process.h"
#include "bedrock/whole_file.h"

namespace {

absl::StatusOr<std::string> AbsoluteDirectory(std::string_view directory) {
  if (directory.empty()) return bedrock::syscalls::getcwd();
  if (directory.starts_with('/')) return std::string(directory);
  ASSIGN_OR_RETURN(std::string here, bedrock::syscalls::getcwd());
  return absl::StrCat(here, "/", directory);
}

absl::StatusOr<std::string> DirectoryOf(std::string_view argv0) {
  if (absl::StrContains(argv0, '/')) {
    std::string path(argv0);
    if (!path.starts_with('/')) {
      ASSIGN_OR_RETURN(std::string here, bedrock::syscalls::getcwd());
      path = absl::StrCat(here, "/", path);
    }
    size_t slash = path.rfind('/');
    return path.substr(0, slash);
  }
  using Variables = absl::flat_hash_map<std::string, std::string>;
  Variables variables = bedrock::ReadEnvironment();
  auto path = variables.find("PATH");
  if (path == variables.end()) {
    return bedrock::InvalidArgumentErrorBuilder() << "PATH is not set";
  }
  for (std::string_view directory : absl::StrSplit(path->second, ':')) {
    std::string candidate = directory.empty()
                                ? std::string(argv0)
                                : absl::StrCat(directory, "/", argv0);
    if (bedrock::syscalls::stat(candidate).ok()) {
      return AbsoluteDirectory(directory);
    }
  }
  return bedrock::InvalidArgumentErrorBuilder() << argv0 << " is not on PATH";
}

absl::StatusOr<std::string> FileBeside(std::string_view directory,
                                       std::string_view name) {
  std::string path = absl::StrCat(directory, "/", name);
  ASSIGN_OR_RETURN(std::string text, bedrock::ReadFileToString(path));
  absl::StripTrailingAsciiWhitespace(&text);
  if (text.empty()) {
    return bedrock::InvalidArgumentErrorBuilder() << path << " is empty";
  }
  return text;
}

// Returns only on failure.
absl::Status Become(std::string_view argv0,
                    std::span<const std::string> arguments) {
  ASSIGN_OR_RETURN(std::string directory, DirectoryOf(argv0));
  ASSIGN_OR_RETURN(std::string z3, FileBeside(directory, "crux_run_z3"));
  ASSIGN_OR_RETURN(std::string option,
                   FileBeside(directory, "crux_run_z3_option"));
  // The first names it by its path: that of @z3_prebuilt finds its files so
  // (third_party/llvm/launcher_main.cc).
  std::vector<std::string> argv = {z3, option};
  argv.insert(argv.end(), arguments.begin(), arguments.end());
  return bedrock::syscalls::execv(z3, argv);
}

}  // namespace

int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> given =
      bedrock::SpanOf(argv, static_cast<size_t>(argc));
  std::span<char *absl_nonnull> args = given.subspan(1);
  absl::Status failed = Become(
      given.front(), std::vector<std::string>(args.begin(), args.end()));
  absl::FPrintF(stderr, "crux_run_z3: %s\n", failed.ToString());
  return 1;
}
