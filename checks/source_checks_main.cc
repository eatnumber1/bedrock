// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Runs each check of this directory on the C and C++ files it is given:
//
//   source_checks [--exceptions=LIST] [--library=LABEL] [--stamp=OUT] FILE...
//
// LIST is the project's list of exceptions (ParseExceptions). LABEL is the
// cc_library that has the files, if one does. OUT is made, empty, if nothing is
// refused: an action of Bazel has to make a file. The exit code is 0 if nothing
// is refused, 3 if something is, and 2 if a file could not be read or is of
// another language, or LIST is wrong.
#include <fcntl.h>

#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/nullability.h"
#include "absl/flags/flag.h"
#include "absl/flags/parse.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_format.h"
#include "bedrock/fd.h"
#include "bedrock/status.h"
#include "bedrock/subprocess.h"
#include "bedrock/syscalls.h"
#include "checks/check_names.h"
#include "checks/exceptions.h"
#include "checks/library_mains.h"
#include "checks/source_checks.h"
#include "groundrules/refusal.h"

// NOLINTBEGIN(misc-use-internal-linkage): the flag objects ABSL_FLAG defines
// are looked up by name from other translation units
// (absl::FindCommandLineFlag).
ABSL_FLAG(std::string, exceptions, "", "The project's list of exceptions.");
ABSL_FLAG(std::string, library, "", "The cc_library that has the files.");
ABSL_FLAG(std::string, stamp, "", "The file to make if nothing is refused.");
// NOLINTEND(misc-use-internal-linkage)

namespace {

// The exit codes: a file is refused, and the checks could not be made.
constexpr int kRefused = 3;
constexpr int kNoVerdict = 2;
// chosen: the usual mode of a file, rw-r--r--.
constexpr mode_t kFileMode = 0644;

absl::StatusOr<std::string> ReadFile(std::string_view path) {
  ASSIGN_OR_RETURN(bedrock::FileDescriptor fd,
                   bedrock::syscalls::open(path, O_RDONLY));
  return bedrock::ReadAll(fd);
}

// The rows of the list that --exceptions names, none without it.
absl::StatusOr<std::vector<groundrules::Exception>> Exceptions() {
  std::string path = absl::GetFlag(FLAGS_exceptions);
  if (path.empty()) return std::vector<groundrules::Exception>();
  ASSIGN_OR_RETURN(std::string text, ReadFile(path));
  ASSIGN_OR_RETURN(
      std::vector<groundrules::Exception> rows,
      groundrules::ParseExceptions(text, groundrules::CheckNames()),
      _.SetPrepend() << path << ": ");
  return rows;
}

// Makes the file that --stamp names.
absl::Status Stamp() {
  std::string path = absl::GetFlag(FLAGS_stamp);
  if (path.empty()) return absl::OkStatus();
  return bedrock::syscalls::open(path, O_CREAT | O_WRONLY, kFileMode).status();
}

absl::StatusOr<std::vector<groundrules::Refusal>> Check(
    const std::vector<std::string_view> &paths) {
  if (paths.empty()) {
    return bedrock::InvalidArgumentErrorBuilder()
           << "usage: source_checks [--exceptions=LIST] [--library=LABEL] "
              "[--stamp=OUT] FILE...";
  }
  ASSIGN_OR_RETURN(std::vector<groundrules::Exception> exceptions,
                   Exceptions());
  std::string library = absl::GetFlag(FLAGS_library);
  std::vector<groundrules::Refusal> refusals;
  for (std::string_view path : paths) {
    if (!groundrules::IsReadByChecks(path)) {
      return bedrock::InvalidArgumentErrorBuilder()
             << path << " is not a .cc, .h or .c file, which no check reads";
    }
    ASSIGN_OR_RETURN(std::string text, ReadFile(path));
    absl::c_move(groundrules::SourceChecks(path, text, exceptions),
                 std::back_inserter(refusals));
    if (library.empty()) continue;
    absl::c_move(groundrules::LibraryDefinesMain(path, text, library),
                 std::back_inserter(refusals));
  }
  if (refusals.empty()) RETURN_IF_ERROR(Stamp());
  return refusals;
}

}  // namespace

// The standard library throws only on allocation failure, which this tool does
// not handle (no catch: style 1.2).
// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc can escape.
int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::vector<std::string_view> paths;
  for (std::string_view argument : absl::ParseCommandLine(argc, argv)) {
    paths.push_back(argument);
  }
  paths.erase(paths.begin());  // the program's own name
  absl::StatusOr<std::vector<groundrules::Refusal>> refusals = Check(paths);
  if (!refusals.ok()) {
    absl::FPrintF(stderr, "source_checks: %s\n", refusals.status().ToString());
    return kNoVerdict;
  }
  absl::PrintF("%s", groundrules::Report(*refusals));
  return refusals->empty() ? 0 : kRefused;
}
