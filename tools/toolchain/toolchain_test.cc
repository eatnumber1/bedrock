// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The C++ toolchain is the pinned clang from toolchains_llvm. INFO is what
// toolchain_probe_main.cc prints: with the toolchain's $(CC) and its
// `--version`. The check itself must pass the pinned clang and reject a host
// gcc and another clang version (testdata/).
//
// No proof, and none tried: which compiler Bazel runs is in no code that a
// prover reads.
#include <string>
#include <string_view>

#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_replace.h"
#include "absl/strings/str_split.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/test_argument.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "tools/script_test.h"

namespace dcfs {
namespace {

using ::testing::HasSubstr;
using ::testing::IsEmpty;

// Moves together with testdata/llvm_23.txt.
constexpr std::string_view kExpectedVersion = "23.1.8";

// Why the compiler that `info` describes is not the pinned clang, or "" if it
// is.
std::string ToolchainProblem(std::string_view info) {
  // The rest is long, and no failure should print it.
  info = info.substr(0, info.find("== include"));
  bool pinned_repository = false;
  for (std::string_view line : absl::StrSplit(info, '\n')) {
    if (absl::StartsWith(line, "CC=") &&
        absl::StrContains(line, "llvm_toolchain")) {
      pinned_repository = true;
    }
  }
  if (!pinned_repository) {
    return absl::StrCat("the compiler is not from @llvm_toolchain:\n", info);
  }
  // The space ends the version: 23.1.80 is another one.
  if (!absl::StrContains(
          info, absl::StrCat("clang version ", kExpectedVersion, " "))) {
    return absl::StrCat("expected clang version ", kExpectedVersion, ":\n",
                        info);
  }
  return "";
}

std::string Fixture(std::string_view name) {
  return absl::StrCat("tools/toolchain/testdata/", name);
}

TEST(ToolchainTest, TheToolchainIsThePinnedClang) {
  ASSERT_OK_AND_ASSIGN(std::string info,
                       ScriptReadFile(TestArgumentPath("info")));
  EXPECT_THAT(ToolchainProblem(info), IsEmpty());
}

TEST(ToolchainTest, ThePinnedClangsInfoIsAccepted) {
  ASSERT_OK_AND_ASSIGN(std::string info,
                       ScriptReadFile(Fixture("llvm_23.txt")));
  EXPECT_THAT(ToolchainProblem(info), IsEmpty());
}

TEST(ToolchainTest, AHostGccIsRejected) {
  ASSERT_OK_AND_ASSIGN(std::string info, ScriptReadFile(Fixture("gcc.txt")));
  EXPECT_THAT(ToolchainProblem(info), HasSubstr("not from @llvm_toolchain"));
}

TEST(ToolchainTest, AnotherClangVersionIsRejected) {
  ASSERT_OK_AND_ASSIGN(std::string info,
                       ScriptReadFile(Fixture("llvm_22.txt")));
  EXPECT_THAT(ToolchainProblem(info), HasSubstr("expected clang version"));
}

TEST(ToolchainTest, AVersionThatOnlyStartsLikeThePinnedOneIsRejected) {
  ASSERT_OK_AND_ASSIGN(std::string info,
                       ScriptReadFile(Fixture("llvm_23.txt")));
  std::string longer = absl::StrReplaceAll(
      info, {{kExpectedVersion, absl::StrCat(kExpectedVersion, "0")}});
  EXPECT_THAT(ToolchainProblem(longer), HasSubstr("expected clang version"));
}

}  // namespace
}  // namespace dcfs
