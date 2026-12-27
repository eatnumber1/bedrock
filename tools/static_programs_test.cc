// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The programs of ours that a build step runs name no loader, so none takes the
// machine's C library. PROGRAMS is their paths.
#include <string>
#include <string_view>
#include <vector>

#include "absl/container/flat_hash_map.h"
#include "absl/strings/match.h"
#include "absl/strings/str_split.h"
#include "bedrock/environment.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::testing::IsEmpty;
using ::testing::Not;

TEST(StaticProgramsTest, NoProgramNamesALoader) {
  using Variables = absl::flat_hash_map<std::string, std::string>;
  ASSERT_OK_AND_ASSIGN(Variables variables, ReadEnvironment());
  std::vector<std::string> programs =
      absl::StrSplit(variables["PROGRAMS"], ' ', absl::SkipEmpty());
  ASSERT_THAT(programs, Not(IsEmpty()));
  std::vector<std::string> dynamic;
  for (const std::string &program : programs) {
    ASSERT_OK_AND_ASSIGN(std::string text, ReadFileToString(program));
    ASSERT_TRUE(absl::StartsWith(text,
                                 "\x7f"
                                 "ELF"))
        << program;
    // The path that the kernel starts first (PT_INTERP).
    if (absl::StrContains(text, "/ld-linux-x86-64.so.2")) {
      dynamic.push_back(program);
    }
  }
  EXPECT_THAT(dynamic, IsEmpty());
}

}  // namespace
}  // namespace bedrock
