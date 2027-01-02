// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/sink_addresses/testonly/optimize.h"

#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/test_argument.h"
#include "bedrock/whole_file.h"
#include "gtest/gtest.h"

namespace bedrock {

absl::StatusOr<Optimized> Optimize(std::string_view text,
                                   const std::vector<std::string> &options) {
  std::string before = absl::StrCat(testing::TempDir(), "/before.ll");
  std::string after = absl::StrCat(testing::TempDir(), "/after.ll");
  RETURN_IF_ERROR(WriteStringToFile(before, text));
  RETURN_IF_ERROR(WriteStringToFile(after, ""));
  std::string clang = TestArgument("clang");
  std::vector<std::string> argv = {
      clang,        "-cc1",
      "-triple",    "x86_64-unknown-linux-gnu",
      "-O1",        absl::StrCat("-fpass-plugin=", TestArgument("plugin")),
      "-emit-llvm", "-o",
      after,        before};
  argv.insert(argv.end(), options.begin(), options.end());
  ASSIGN_OR_RETURN(ProgramRun run, RunProgram(clang, argv, Capture::kOutput));
  ASSIGN_OR_RETURN(std::string optimized, ReadFileToString(after));
  return Optimized{
      .wait_status = run.wait_status, .text = optimized, .errors = run.output};
}

}  // namespace bedrock
