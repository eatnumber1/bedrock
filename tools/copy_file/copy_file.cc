// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// copy_file FROM TO: what `cp` does, for an action of the build, which uses no
// program of the machine. The copy has the permissions of the file.
//
// No testonly: the trees of Debian packages, which programs are built with,
// depend on it.
#include <sys/stat.h>
#include <sys/types.h>

#include <cstddef>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/strings/str_format.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/fd.h"
#include "bedrock/span_of.h"
#include "bedrock/whole_file.h"

namespace {

absl::Status Copy(std::string_view from, std::string_view to) {
  constexpr mode_t kPermissions = 0777;
  ASSIGN_OR_RETURN(struct stat attributes,
                   bedrock::BackingFstatat(bedrock::DirFd::kCwd, from),
                   _.SetPrepend() << from << ": ");
  ASSIGN_OR_RETURN(std::string contents, bedrock::ReadFileToString(from));
  RETURN_IF_ERROR(bedrock::WriteStringToFile(to, contents));
  return bedrock::BackingFchmodat(bedrock::DirFd::kCwd, to,
                                  attributes.st_mode & kPermissions,
                                  /*flags=*/0);
}

}  // namespace

// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc can escape.
int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> arguments =
      bedrock::SpanOf(argv, static_cast<size_t>(argc)).subspan(1);
  if (arguments.size() != 2) {
    absl::FPrintF(stderr, "usage: copy_file FROM TO\n");
    return 2;
  }
  absl::Status status = Copy(arguments[0], arguments[1]);
  if (status.ok()) return 0;
  absl::FPrintF(stderr, "copy_file: %s\n", status.ToString());
  return 1;
}
