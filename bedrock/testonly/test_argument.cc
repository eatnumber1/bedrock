// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/testonly/test_argument.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/proc_file.h"
#include "bedrock/syscalls.h"
#include "gtest/gtest.h"

namespace bedrock {

std::optional<std::string> FindTestArgument(std::string_view name) {
  // gtest_main has the arguments and gives them to nobody.
  absl::StatusOr<std::string> arguments = ReadProcFile("/proc/self/cmdline");
  if (!arguments.ok()) {
    ADD_FAILURE() << arguments.status();
    return std::nullopt;
  }
  std::string flag = absl::StrCat("--", name, "=");
  for (std::string_view argument : absl::StrSplit(*arguments, '\0')) {
    if (absl::ConsumePrefix(&argument, flag)) return std::string(argument);
  }
  return std::nullopt;
}

std::string TestArgument(std::string_view name) {
  std::optional<std::string> value = FindTestArgument(name);
  if (!value.has_value()) {
    ADD_FAILURE() << "the test has no argument --" << name << "=";
    return "";
  }
  return *std::move(value);
}

std::string TestArgumentPath(std::string_view name) {
  std::string path = TestArgument(name);
  if (path.empty() || path.starts_with('/')) return path;
  absl::StatusOr<std::string> here = syscalls::getcwd();
  if (!here.ok()) {
    ADD_FAILURE() << here.status();
    return "";
  }
  return absl::StrCat(*here, "/", path);
}

}  // namespace bedrock
