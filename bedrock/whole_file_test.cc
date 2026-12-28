// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/whole_file.h"

#include <cstddef>
#include <string>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;
using ::testing::ElementsAre;
using ::testing::ElementsAreArray;
using ::testing::IsEmpty;

// A path of this test's own, where nothing is yet.
std::string NewPath() {
  return absl::StrCat(
      ::testing::TempDir(), "/",
      ::testing::UnitTest::GetInstance()->current_test_info()->name());
}

TEST(WholeFileTest, AFileIsReadAsItWasWritten) {
  std::string path = NewPath();
  // More than one read takes, with a NUL.
  constexpr size_t kBytes = 10000;
  std::string text(kBytes, 'x');
  text[kBytes / 2] = '\0';
  ASSERT_THAT(WriteStringToFile(path, text), IsOk());
  EXPECT_THAT(ReadFileToString(path), IsOkAndHolds(text));
  EXPECT_THAT(FileSize(path), IsOkAndHolds(text.size()));

  ASSERT_THAT(WriteStringToFile(path, "less"), IsOk());
  EXPECT_THAT(ReadFileToString(path), IsOkAndHolds("less"));
}

TEST(WholeFileTest, ADirectoryIsListedSorted) {
  std::string path = NewPath();
  ASSERT_THAT(MakeDirectory(path), IsOk());
  EXPECT_THAT(ListDirectory(path), IsOkAndHolds(IsEmpty()));
  ASSERT_THAT(WriteStringToFile(absl::StrCat(path, "/b"), ""), IsOk());
  ASSERT_THAT(MakeDirectory(absl::StrCat(path, "/a")), IsOk());
  ASSERT_THAT(WriteStringToFile(absl::StrCat(path, "/.c"), ""), IsOk());
  EXPECT_THAT(ListDirectory(path), IsOkAndHolds(ElementsAre(".c", "a", "b")));
}

TEST(WholeFileTest, ADirectoryLargerThanTheBufferIsListedWhole) {
  std::string path = NewPath();
  ASSERT_THAT(MakeDirectory(path), IsOk());
  // Each takes 224 bytes of the 32 KiB that one call can give.
  constexpr size_t kFiles = 400;
  std::vector<std::string> names;
  for (size_t i = 0; i < kFiles; ++i) {
    names.push_back(absl::StrFormat("%0200d", i));
    ASSERT_THAT(WriteStringToFile(absl::StrCat(path, "/", names.back()), ""),
                IsOk());
  }
  EXPECT_THAT(ListDirectory(path), IsOkAndHolds(ElementsAreArray(names)));
}

TEST(WholeFileTest, WhatIsNotThereIsAnError) {
  std::string path = absl::StrCat(NewPath(), "/file");
  EXPECT_THAT(ReadFileToString(path), StatusIs(absl::StatusCode::kNotFound));
  EXPECT_THAT(FileSize(path), StatusIs(absl::StatusCode::kNotFound));
  EXPECT_THAT(ListDirectory(path), StatusIs(absl::StatusCode::kNotFound));
  EXPECT_THAT(MakeDirectory(path), StatusIs(absl::StatusCode::kNotFound));
  EXPECT_THAT(WriteStringToFile(path, "text"),
              StatusIs(absl::StatusCode::kNotFound));
}

}  // namespace
}  // namespace bedrock
