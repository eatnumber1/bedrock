// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The functions of a library that have no guarantee are those that are written
// down, and so are the variables that the others may use. `--list` names the
// list of the library (guarantee_list.h), and `--no_guarantee` and `--globals`
// have their symbols, by spaces.
//
// No proof: it compares one file of the build with one line of a BUILD file.
// None tried.
#include <string>
#include <string_view>
#include <vector>

#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "bedrock/testonly/test_argument.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::testing::UnorderedElementsAreArray;

TEST(GuaranteeListTest, WhatIsNotProvedIsWrittenDown) {
  ASSERT_OK_AND_ASSIGN(std::string list,
                       ReadFileToString(TestArgument("list")));
  std::vector<std::string> unproved;
  std::vector<std::string> globals;
  for (std::string_view line : absl::StrSplit(list, '\n')) {
    if (absl::ConsumePrefix(&line, "no guarantee ")) {
      unproved.emplace_back(line);
    }
    if (absl::ConsumePrefix(&line, "global ")) globals.emplace_back(line);
  }
  std::vector<std::string> may_be_unproved =
      absl::StrSplit(TestArgument("no_guarantee"), ' ', absl::SkipEmpty());
  EXPECT_THAT(unproved, UnorderedElementsAreArray(may_be_unproved))
      << "give the function a Guarantee (bedrock/guarantee.h), or name it in "
         "the `no_guarantee` of guarantees_here(), with the reason";
  std::vector<std::string> may_be_used =
      absl::StrSplit(TestArgument("globals"), ' ', absl::SkipEmpty());
  EXPECT_THAT(globals, UnorderedElementsAreArray(may_be_used))
      << "a function with a Guarantee must not use the variable: give it what "
         "it reads as an argument, or name the variable in the `globals` of "
         "guarantees_here(), with the reason why it does no harm";
}

}  // namespace
}  // namespace bedrock
