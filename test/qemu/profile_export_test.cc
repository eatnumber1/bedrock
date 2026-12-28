// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What becomes of the profiles of instrumented programs (profile_export.h),
// with fake_llvm_tool.cc for llvm-profdata and llvm-cov.
#include "test/qemu/profile_export.h"

#include <string>
#include <string_view>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "test/qemu/test_environment_value.h"

namespace dcfs {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;

class ProfileExportTest : public testing::Test {
 protected:
  void SetUp() override {
    absl::StatusOr<std::string> work =
        MakeTempDirectory(TestEnvironmentValue("TEST_TMPDIR"), "export.");
    ASSERT_THAT(work, IsOk());
    work_ = *work;
    ASSERT_THAT(MakeDirectory(Path("raw")), IsOk());
  }

  void TearDown() override { RemoveAll(work_); }

  std::string Path(std::string_view name) const {
    return absl::StrCat(work_, "/", name);
  }

  void Profile(std::string_view name, std::string_view bytes) const {
    ASSERT_THAT(WriteStringToFile(Path(absl::StrCat("raw/", name)), bytes),
                IsOk());
  }

  absl::Status Export() const {
    std::string tool = TestEnvironmentValue("FAKE_LLVM_TOOL");
    return ExportProfiles({.llvm_profdata = tool, .llvm_cov = tool},
                          Path("raw"), {"first", "second", "third"},
                          Path("lcov"));
  }

  std::string work_;
};

// The tools' own words on stderr are not in the report, a file of another
// name is no profile, and the first binary is the one named without -object.
TEST_F(ProfileExportTest, TheReportIsOfEachProfileAndEachBinary) {
  Profile("b.profraw", "DA:2,7");
  Profile("a.profraw", "DA:1,5");
  Profile("notes", "DA:3,9");
  ASSERT_THAT(Export(), IsOk());
  EXPECT_THAT(
      ReadFileToString(Path("lcov")),
      IsOkAndHolds(absl::StrCat(
          "SF:bedrock/a.cc\n#-format=lcov -instr-profile=",
          Path("raw/merged.profdata"),
          " -ignore-filename-regex=(^|/)external/|_test\\.cc$|/testonly/ "
          "-object=second -object=third first\nDA:1,5\nDA:2,7\n")));
}

TEST_F(ProfileExportTest, NoProfileIsAnEmptyReport) {
  ASSERT_THAT(Export(), IsOk());
  EXPECT_THAT(ReadFileToString(Path("lcov")), IsOkAndHolds(""));
}

TEST_F(ProfileExportTest, EveryUnreadableProfileIsNamed) {
  Profile("a.profraw", "unreadable");
  Profile("b.profraw", "DA:1,5");
  ASSERT_THAT(syscalls::symlink("nowhere", Path("raw/c.profraw")), IsOk());
  testing::internal::CaptureStderr();
  absl::Status status = Export();
  std::string said = testing::internal::GetCapturedStderr();
  EXPECT_THAT(status, StatusIs(absl::StatusCode::kDataLoss,
                               HasSubstr("2 unreadable profiles")));
  EXPECT_THAT(said, HasSubstr("raw/a.profraw"));
  EXPECT_THAT(said, HasSubstr("raw/c.profraw"));
  EXPECT_FALSE(FileSize(Path("lcov")).ok());
}

TEST_F(ProfileExportTest, AMergeThatFailsIsAnError) {
  Profile("a.profraw", "no merge");
  EXPECT_THAT(Export(),
              StatusIs(absl::StatusCode::kInternal, HasSubstr("merge failed")));
}

TEST_F(ProfileExportTest, AnExportThatFailsIsAnError) {
  Profile("a.profraw", "no export");
  EXPECT_THAT(Export(), StatusIs(absl::StatusCode::kInternal,
                                 HasSubstr("export failed")));
}

TEST_F(ProfileExportTest, ProfilesOfNoBinaryAreAnError) {
  Profile("a.profraw", "DA:1,5");
  std::string tool = TestEnvironmentValue("FAKE_LLVM_TOOL");
  EXPECT_THAT(ExportProfiles({.llvm_profdata = tool, .llvm_cov = tool},
                             Path("raw"), {}, Path("lcov")),
              StatusIs(absl::StatusCode::kInvalidArgument,
                       HasSubstr("no binary wrote the profiles")));
}

TEST_F(ProfileExportTest, AnArtifactFailsTheRunAndIsNamed) {
  Profile("a.profraw", "DA:9,18446744073709551615");
  testing::internal::CaptureStderr();
  absl::Status status = Export();
  std::string said = testing::internal::GetCapturedStderr();
  EXPECT_THAT(status, StatusIs(absl::StatusCode::kDataLoss));
  EXPECT_THAT(said,
              HasSubstr("\nbedrock/a.cc:9 line count 18446744073709551615\n"));
}

TEST(NameSourcesInTree, OnlyTheCompilationDirectoryIsTakenOff) {
  EXPECT_EQ(NameSourcesInTree("SF:/proc/self/cwd/dcfs/a.cc\nDA:1,1\n"
                              "SF:/usr/include/b.h\n"),
            "SF:dcfs/a.cc\nDA:1,1\nSF:/usr/include/b.h\n");
}

TEST(UnderflowArtifacts, AreTheCountsFromHalfOfTheRangeOf32BitsOn) {
  EXPECT_THAT(UnderflowArtifacts("SF:a.cc\nDA:1,2147483647\nDA:2,2147483648\n"
                                 "BRDA:3,0,0,2147483647\nBRDA:3,0,1,-\n"
                                 "SF:b.cc\nBRDA:4,1,2,4294967295\n"),
              ElementsAre("a.cc:2 line count 2147483648",
                          "b.cc:4 branch 1.2 count 4294967295"));
}

TEST(UnderflowArtifacts, ARecordThatLacksItsCountIsNamed) {
  EXPECT_THAT(UnderflowArtifacts("SF:a.cc\nDA:1\nDA:1,x\nBRDA:1,0,0\n"),
              ElementsAre("a.cc: no count: DA:1", "a.cc:1 line count x",
                          "a.cc: no count: BRDA:1,0,0"));
}

TEST(UnderflowArtifacts, OtherRecordsHaveNoCount) {
  EXPECT_THAT(UnderflowArtifacts("SF:a.cc\nFNDA:4294967295,f\nLF:4294967295\n"
                                 "end_of_record\n"),
              IsEmpty());
}

}  // namespace
}  // namespace dcfs
