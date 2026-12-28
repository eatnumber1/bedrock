// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Prints pinned.json or, of dependency sets, the .deb files (debs_lock.h):
//
//   bazel run //third_party/debian:lock_debs -- "$PWD"/MODULE.bazel.lock
//   bazel run //third_party/debian:lock_debs -- "$PWD"/MODULE.bazel.lock SET...
//
// The path is absolute: `bazel run` starts the tool in its runfiles.
#include <fcntl.h>

#include <cstddef>
#include <span>
#include <string>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_format.h"
#include "bedrock/fd.h"
#include "bedrock/span_of.h"
#include "bedrock/subprocess.h"
#include "bedrock/syscalls.h"
#include "third_party/debian/debs_lock.h"

namespace {

absl::StatusOr<std::string> Lock(const std::string &path,
                                 std::span<const std::string> sets) {
  ASSIGN_OR_RETURN(dcfs::FileDescriptor fd,
                   dcfs::syscalls::open(path, O_RDONLY));
  ASSIGN_OR_RETURN(std::string module_lock, dcfs::ReadAll(fd));
  return sets.empty() ? dcfs::PinnedPackages(module_lock)
                      : dcfs::LockedDebsOfSets(module_lock, sets);
}

}  // namespace

// The standard library throws only on allocation failure, which this tool does
// not handle (no catch: style 1.2).
// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc can escape.
int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> args =
      dcfs::SpanOf(argv, static_cast<size_t>(argc));
  constexpr size_t kModuleLock = 1;
  constexpr size_t kSets = 2;
  constexpr int kNothingPrinted = 2;
  if (args.size() < kSets) {
    absl::FPrintF(stderr, "usage: lock_debs MODULE.bazel.lock [SET...]\n");
    return kNothingPrinted;
  }
  std::span<char *absl_nonnull> named = args.subspan(kSets);
  std::vector<std::string> sets(named.begin(), named.end());
  absl::StatusOr<std::string> lock = Lock(args[kModuleLock], sets);
  if (!lock.ok()) {
    absl::FPrintF(stderr, "lock_debs: %s\n", lock.status().ToString());
    return kNothingPrinted;
  }
  absl::PrintF("%s", *lock);
  return 0;
}
