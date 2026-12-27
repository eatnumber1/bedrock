// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// make_debian_tree TREE REPORT [--exclude=PATH]... TAR...: unpacks the packages
// into the directory TREE (unpacked_debs.h), makes its links ones that Bazel
// takes, and writes to REPORT what that changed (tree_links.h).
#include <cstddef>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/strings/str_format.h"
#include "absl/strings/strip.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/whole_file.h"
#include "third_party/debian/tree_links.h"
#include "third_party/debian/unpacked_debs.h"

namespace dcfs {
namespace {

absl::Status Run(std::span<const std::string> arguments) {
  // The tree and the report.
  constexpr size_t kOutputs = 2;
  if (arguments.size() < kOutputs) {
    return InvalidArgumentErrorBuilder()
           << "usage: make_debian_tree TREE REPORT [--exclude=PATH]... TAR...";
  }
  std::vector<std::string> exclude;
  std::vector<std::string> tars;
  for (std::string_view argument : arguments.subspan(kOutputs)) {
    bool excluded = absl::ConsumePrefix(&argument, "--exclude=");
    (excluded ? exclude : tars).emplace_back(argument);
  }
  RETURN_IF_ERROR(UnpackDebs(tars, exclude, arguments[0]));
  ASSIGN_OR_RETURN(TreeReport report, NormaliseTree(arguments[0]));
  return WriteStringToFile(arguments[1], FormatReport(report));
}

}  // namespace
}  // namespace dcfs

// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc can escape.
int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> given =
      dcfs::SpanOf(argv, static_cast<size_t>(argc)).subspan(1);
  absl::Status status =
      dcfs::Run(std::vector<std::string>(given.begin(), given.end()));
  if (status.ok()) return 0;
  absl::FPrintF(stderr, "make_debian_tree: %s\n", status.ToString());
  return 1;
}
