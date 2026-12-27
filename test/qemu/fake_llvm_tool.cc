// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// A stand-in for llvm-profdata and llvm-cov, for the tests of what turns
// profiles into lcov (profile_export.h). A profile is any file:
//   show FILE              exits 3 if the file holds "unreadable"
//   merge ... -o OUT FILE...  writes each FILE's bytes to OUT, a line each
//   export ... -instr-profile=IN ...  prints, as an lcov file would, a source
//                          below /proc/self/cwd, then its arguments after
//                          `export` as a comment, then the bytes of IN
// A profile that holds "no merge" or "no export" makes that step exit 3.
#include <cstddef>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_join.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/testonly/files.h"

namespace {

constexpr int kFailureStatus = 3;
constexpr std::string_view kProfileFlag = "-instr-profile=";

absl::Status Merge(const std::vector<std::string> &arguments) {
  std::string out;
  std::string merged;
  for (std::size_t index = 1; index < arguments.size(); ++index) {
    if (arguments[index] == "-o" && index + 1 < arguments.size()) {
      out = arguments[++index];
    } else if (!arguments[index].starts_with('-')) {
      ASSIGN_OR_RETURN(std::string bytes,
                       dcfs::ReadFileToString(arguments[index]));
      absl::StrAppend(&merged, bytes, "\n");
    }
  }
  if (absl::StrContains(merged, "no merge")) {
    return dcfs::DataLossErrorBuilder() << "told not to merge";
  }
  return dcfs::WriteStringToFile(out, merged);
}

absl::Status Export(const std::vector<std::string> &arguments) {
  std::string merged;
  for (std::string argument : arguments) {
    if (!argument.starts_with(kProfileFlag)) continue;
    argument.erase(0, kProfileFlag.size());
    ASSIGN_OR_RETURN(merged, dcfs::ReadFileToString(argument));
  }
  if (absl::StrContains(merged, "no export")) {
    return dcfs::DataLossErrorBuilder() << "told not to export";
  }
  absl::FPrintF(stderr, "warning: a word on stderr\n");
  absl::PrintF("SF:/proc/self/cwd/bedrock/a.cc\n#%s\n%s",
               absl::StrJoin(std::span(arguments).subspan(1), " "), merged);
  return absl::OkStatus();
}

absl::Status Show(const std::vector<std::string> &arguments) {
  ASSIGN_OR_RETURN(std::string bytes, dcfs::ReadFileToString(arguments[1]));
  if (absl::StrContains(bytes, "unreadable")) {
    return dcfs::DataLossErrorBuilder() << "told not to read";
  }
  return absl::OkStatus();
}

absl::Status Run(const std::vector<std::string> &arguments) {
  if (arguments.size() < 2) {
    return dcfs::InvalidArgumentErrorBuilder() << "no command and file";
  }
  if (arguments[0] == "merge") return Merge(arguments);
  if (arguments[0] == "export") return Export(arguments);
  return Show(arguments);
}

}  // namespace

int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *> argv_span = dcfs::SpanOf(argv, static_cast<size_t>(argc));
  std::span<char *> rest = argv_span.subspan(1);
  absl::Status status = Run({rest.begin(), rest.end()});
  if (status.ok()) return 0;
  absl::FPrintF(stderr, "fake_llvm_tool: %s\n", status.ToString());
  return kFailureStatus;
}
