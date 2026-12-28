// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The profiles that instrumented programs wrote, as an lcov file: what
// llvm-profdata and llvm-cov make of them, for our own code only.
#ifndef TEST_QEMU_PROFILE_EXPORT_H_
#define TEST_QEMU_PROFILE_EXPORT_H_

#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"

namespace dcfs {

struct ProfileTools {
  std::string llvm_profdata;
  std::string llvm_cov;
};

// Merges each `.profraw` of `directory` (into its `merged.profdata`) and
// writes the lcov of `objects`, the binaries that wrote them, to `lcov`. No
// profile at all is no error, and an empty file: no instrumented program
// exited normally. An error, said on stderr, are:
// - a profile that cannot be read, since its program was killed as it wrote
//   it: less coverage than ran must not pass;
// - a count of UnderflowArtifacts;
// - a tool that fails.
absl::Status ExportProfiles(const ProfileTools &tools,
                            const std::string &directory,
                            const std::vector<std::string> &objects,
                            const std::string &lcov);

// `lcov` with its sources named as the source tree has them. The compiler
// records them below /proc/self/cwd, Bazel's compilation directory.
std::string NameSourcesInTree(std::string_view lcov);

// The lines and branches of `lcov` whose count is 2^31 or more, each as
// `FILE:LINE line count N` or `FILE:LINE branch B.N count N`. That is no count
// but a negative difference of region counters, printed as 2^32-1 or 2^64-1: a
// function that returns in two processes (a fork) makes one. Summed into a
// combined report it would look like a count. A record that lacks its count is
// named too, as `FILE: no count: RECORD`.
std::vector<std::string> UnderflowArtifacts(std::string_view lcov);

}  // namespace dcfs

#endif  // TEST_QEMU_PROFILE_EXPORT_H_
