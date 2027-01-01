// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/tidy_plugin/testonly/plugin_findings.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "absl/container/btree_map.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "bedrock/ret_check.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/test_argument.h"
#include "bedrock/whole_file.h"
#include "gtest/gtest.h"
#include "re2/re2.h"

namespace bedrock {

absl::StatusOr<std::vector<std::string>> UnlikeMarks(std::string_view check,
                                                     std::string_view library,
                                                     std::string_view text,
                                                     std::string_view another) {
  std::string directory = testing::TempDir();
  std::string path = absl::StrCat(directory, "/source.cc");
  RETURN_IF_ERROR(WriteStringToFile(path, text));
  RETURN_IF_ERROR(
      WriteStringToFile(absl::StrCat(directory, "/library.h"), library));
  std::string left_out = absl::StrCat(directory, "/left_out.h");
  RETURN_IF_ERROR(WriteStringToFile(left_out, another));
  std::string program = TestArgument("clang_tidy");
  std::vector<std::string> argv = {
      program,
      "--quiet",
      "--config={ExcludeHeaderFilterRegex: 'left_out'}",
      absl::StrCat("--checks=-*,", check),
      absl::StrCat("--load=", TestArgument("plugin")),
      path,
      "--",
      "-xc++",
      "-std=c++20",
      "-nostdinc",
      "-Wthread-safety",
      absl::StrCat("-isystem", directory),
      "-includelibrary.h",
      absl::StrCat("-include", left_out)};
  ASSIGN_OR_RETURN(ProgramRun run, RunProgram(program, argv, Capture::kStdout));
  RET_CHECK_EQ(run.wait_status, 0) << run.output;

  absl::btree_map<size_t, std::string> found;
  std::string_view rest = run.output;
  size_t line = 0;
  std::string message;
  while (RE2::FindAndConsume(&rest, R"(source\.cc:(\d+):\d+: warning: (.*))",
                             &line, &message)) {
    found.emplace(line, message);
  }
  std::vector<std::string> unlike;
  line = 0;
  for (std::string_view written : absl::StrSplit(text, '\n')) {
    ++line;
    auto finding = found.find(line);
    bool marked = absl::EndsWith(written, "// HIT");
    if (marked && finding == found.end()) {
      unlike.push_back(absl::StrCat("not found: ", written));
    } else if (!marked && finding != found.end()) {
      unlike.push_back(absl::StrCat(finding->second, ": ", written));
    }
  }
  return unlike;
}

}  // namespace bedrock
