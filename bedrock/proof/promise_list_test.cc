// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The functions of a library that promise nothing are those that are written
// down. `LIST` names the list of the library (promise_list.h), and `NO_PROMISE`
// has their symbols, by spaces.
//
// No proof: it compares one file of the build with one line of a BUILD file.
// None tried.
#include <string>
#include <string_view>
#include <vector>

#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/environment.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::testing::UnorderedElementsAreArray;

TEST(PromiseListTest, WhatPromisesNothingIsWrittenDown) {
  ASSERT_OK_AND_ASSIGN(auto environment, ReadEnvironment());
  ASSERT_OK_AND_ASSIGN(std::string list, ReadFileToString(environment["LIST"]));
  std::vector<std::string> none;
  for (std::string_view line : absl::StrSplit(list, '\n')) {
    if (absl::ConsumePrefix(&line, "no promise ")) none.emplace_back(line);
  }
  std::vector<std::string> written =
      absl::StrSplit(environment["NO_PROMISE"], ' ', absl::SkipEmpty());
  EXPECT_THAT(none, UnorderedElementsAreArray(written))
      << "give the function a Promise (bedrock/promise.h), or name it in the "
         "`no_promise` of promises_here(), with the reason";
}

}  // namespace
}  // namespace bedrock
