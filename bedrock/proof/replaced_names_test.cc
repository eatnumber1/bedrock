// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What the stubs of a proof replace of the code it links is what is written
// down. `REPLACED` names the file of the symbols that both sides define
// (bitcode.bzl, replaced_names), `STUBS` the list of what proof_only/stubs.cc
// may replace, `BESIDE` has what this proof replaces beside that, by spaces,
// and `MAYBE` what it replaces where the code it links has it.
#include <string>
#include <string_view>
#include <vector>

#include "absl/strings/match.h"
#include "absl/strings/str_split.h"
#include "bedrock/environment.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::testing::IsSubsetOf;
using ::testing::IsSupersetOf;

std::vector<std::string> Names(std::string_view text) {
  return absl::StrSplit(text, absl::ByAnyChar(" \n"), absl::SkipEmpty());
}

std::vector<std::string> NamesOfList(std::string_view text) {
  std::vector<std::string> names;
  for (std::string_view line : absl::StrSplit(text, '\n', absl::SkipEmpty())) {
    if (!absl::StartsWith(line, "#")) names.emplace_back(line);
  }
  return names;
}

TEST(ReplacedNamesTest, WhatTheStubsReplaceIsWrittenDown) {
  ASSERT_OK_AND_ASSIGN(auto environment, ReadEnvironment());
  ASSERT_OK_AND_ASSIGN(std::string text,
                       ReadFileToString(environment["REPLACED"]));
  ASSERT_OK_AND_ASSIGN(std::string stubs,
                       ReadFileToString(environment["STUBS"]));
  std::vector<std::string> replaced = Names(text);
  std::vector<std::string> beside = Names(environment["BESIDE"]);
  std::vector<std::string> maybe = Names(environment["MAYBE"]);
  // A proof need not link all that the stubs of every proof may replace.
  EXPECT_THAT(replaced, IsSupersetOf(beside));
  std::vector<std::string> written = NamesOfList(stubs);
  written.insert(written.end(), beside.begin(), beside.end());
  written.insert(written.end(), maybe.begin(), maybe.end());
  EXPECT_THAT(replaced, IsSubsetOf(written));
}

}  // namespace
}  // namespace bedrock
