// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Keeps a project's copies of the files that bedrock makes for it
// (groundrules/shared_files.bzl):
//
//   shared_files TARGET check COPY=BUILT...
//   shared_files TARGET update COPY=BUILT... CHECKOUT
//
// COPY is the path of the checked-in file from the root of the project, and
// BUILT the file that the build made. `check` fails and names each COPY that is
// not BUILT, and a .bazelrc beside a bedrock.bazelrc that does not begin with
// its import. `update` makes each so in CHECKOUT, and prints those it changed.
// TARGET is the one that runs `update`, for the messages.

#include <sys/types.h>

#include <algorithm>
#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/whole_file.h"

namespace {

struct SharedFile {
  std::string copy;
  std::string built;
};

absl::StatusOr<std::vector<SharedFile>> ParseFiles(
    std::span<const std::string> arguments) {
  std::vector<SharedFile> files;
  for (const std::string &argument : arguments) {
    size_t equals = argument.find('=');
    if (equals == std::string::npos) {
      return bedrock::InvalidArgumentErrorBuilder()
             << "'" << argument << "' is not COPY=BUILT";
    }
    files.push_back({.copy = argument.substr(0, equals),
                     .built = argument.substr(equals + 1)});
  }
  return files;
}

// The file at `path`, or an empty text, which no shared file has, if there is
// none.
absl::StatusOr<std::string> ReadCopy(std::string_view path) {
  absl::StatusOr<std::string> text = bedrock::ReadFileToString(path);
  if (absl::IsNotFound(text.status())) return "";
  return text;
}

// The first line, from 1, in which `a` and `b` differ.
std::ptrdiff_t DifferentLine(std::string_view a, std::string_view b) {
  return 1 + std::count(a.begin(), absl::c_mismatch(a, b).first, '\n');
}

std::string UpdateCommand(std::string_view target) {
  return absl::StrCat("bazel run ", target, " -- \"$PWD\"");
}

// Fails unless the first line of `path`, a .bazelrc, but for comments, is the
// import. One that came after another would win over it.
absl::Status CheckImport(std::string_view path) {
  constexpr std::string_view kImport = "import %workspace%/bedrock.bazelrc";
  ASSIGN_OR_RETURN(std::string text, ReadCopy(path));
  for (std::string_view line : absl::StrSplit(text, '\n')) {
    line = absl::StripAsciiWhitespace(line);
    if (line.empty() || line.starts_with('#')) continue;
    if (line == kImport) return absl::OkStatus();
    break;
  }
  return bedrock::FailedPreconditionErrorBuilder()
         << path << " does not begin with the flags of every project; fix: "
         << "put the line `" << kImport << "` before its own";
}

absl::Status Check(std::string_view target, std::span<const SharedFile> files) {
  std::string wrong;
  for (const SharedFile &file : files) {
    ASSIGN_OR_RETURN(std::string copy, ReadCopy(file.copy));
    ASSIGN_OR_RETURN(std::string built, bedrock::ReadFileToString(file.built));
    if (copy == built) continue;
    absl::StrAppend(&wrong, file.copy,
                    copy.empty() ? " is missing"
                                 : absl::StrCat(" differs at line ",
                                                DifferentLine(copy, built)),
                    "; ");
  }
  if (!wrong.empty()) {
    return bedrock::FailedPreconditionErrorBuilder()
           << wrong << "fix: " << UpdateCommand(target);
  }
  for (const SharedFile &file : files) {
    std::string_view root = file.copy;
    if (!absl::ConsumeSuffix(&root, "bedrock.bazelrc")) continue;
    RETURN_IF_ERROR(CheckImport(absl::StrCat(root, ".bazelrc")));
  }
  return absl::OkStatus();
}

// Makes the directories of `path` that are below `root` and not there.
absl::Status MakeParents(std::string_view root, std::string_view path) {
  constexpr mode_t kMode = 0755;  // rwxr-xr-x, as git makes them
  for (size_t slash = path.find('/'); slash != std::string_view::npos;
       slash = path.find('/', slash + 1)) {
    absl::Status made = bedrock::BackingMkdirat(
        bedrock::DirFd::kCwd, absl::StrCat(root, path.substr(0, slash)), kMode);
    if (!absl::IsAlreadyExists(made)) RETURN_IF_ERROR(made);
  }
  return absl::OkStatus();
}

absl::Status Update(std::string_view target, std::span<const SharedFile> files,
                    std::string_view checkout) {
  std::string root = absl::StrCat(checkout, "/");
  RETURN_IF_ERROR(
      bedrock::ReadFileToString(absl::StrCat(root, "MODULE.bazel")).status())
          .SetPrepend()
      << "'" << checkout
      << "' is not the root of a project; fix: " << UpdateCommand(target)
      << ", at the root: ";
  for (const SharedFile &file : files) {
    std::string path = absl::StrCat(root, file.copy);
    ASSIGN_OR_RETURN(std::string copy, ReadCopy(path));
    ASSIGN_OR_RETURN(std::string built, bedrock::ReadFileToString(file.built));
    if (copy == built) continue;
    RETURN_IF_ERROR(MakeParents(root, file.copy));
    RETURN_IF_ERROR(bedrock::WriteStringToFile(path, built));
    absl::PrintF("%s\n", file.copy);
  }
  return absl::OkStatus();
}

absl::Status Run(std::span<const std::string> arguments) {
  std::string command = arguments.size() < 2 ? "" : arguments[1];
  if (command == "check") {
    ASSIGN_OR_RETURN(std::vector<SharedFile> files,
                     ParseFiles(arguments.subspan(2)));
    return Check(arguments.front(), files);
  }
  if (command == "update" && arguments.size() > 2) {
    ASSIGN_OR_RETURN(std::vector<SharedFile> files,
                     ParseFiles(arguments.subspan(2, arguments.size() - 3)));
    return Update(arguments.front(), files, arguments.back());
  }
  return bedrock::InvalidArgumentErrorBuilder()
         << "usage: shared_files TARGET check COPY=BUILT... or shared_files "
         << "TARGET update COPY=BUILT... CHECKOUT";
}

}  // namespace

// The standard library throws only on allocation failure, which this tool does
// not handle (no catch: style 1.2).
// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc can escape.
int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::vector<std::string> arguments;
  for (std::string_view argument :
       bedrock::SpanOf(argv, static_cast<size_t>(argc)).subspan(1)) {
    arguments.emplace_back(argument);
  }
  absl::Status status = Run(arguments);
  if (!status.ok()) {
    absl::FPrintF(stderr, "shared_files: %s\n", status.ToString());
    return 1;
  }
  return 0;
}
