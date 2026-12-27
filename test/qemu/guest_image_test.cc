// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "test/qemu/guest_image.h"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/strings/str_cat.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "test/qemu/cpio_newc.h"
#include "test/qemu/gzip_unpacked_size.h"
#include "test/qemu/small_elf.h"
#include "tools/script_test.h"

namespace dcfs {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;
using ::testing::HasSubstr;

// What every image starts with, and the directories that a test adds.
void AddStart(CpioWriter &archive,
              const std::vector<std::string> &directories = {}) {
  for (std::string_view directory :
       {"bin", "dev", "proc", "sys", "tests", "tmp"}) {
    archive.AddDirectory(directory);
  }
  for (std::string_view directory : directories) {
    archive.AddDirectory(directory);
  }
  archive.AddLink("bin/sh", "busybox");
  archive.AddLink("lib", "usr/lib");
  archive.AddLink("lib64", "usr/lib64");
  archive.AddLink("usr/lib64/ld-linux-x86-64.so.2",
                  "../lib/x86_64-linux-gnu/ld-linux-x86-64.so.2");
  archive.AddDirectory("usr/lib");
}

class GuestImageTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ASSERT_OK_AND_ASSIGN(root_, ScriptNewDirectory("image"));
    parts_.sysroot = root_;
  }

  // The path of a new file of this machine.
  std::string File(std::string_view name, std::string_view contents) const {
    std::string path = absl::StrCat(root_, "/", name);
    EXPECT_THAT(ScriptWriteFile(path, contents), IsOk());
    return path;
  }

  std::string root_;
  GuestImageParts parts_;
};

TEST_F(GuestImageTest, HoldsItsPartsAtTheirPlaces) {
  parts_.directories = {"mnt", "test/data"};
  parts_.files = {{"init", File("some_init", "#!/bin/sh\n")},
                  {"test/data/deep/file", File("data", "data")}};
  parts_.texts = {{"test/args", "--one two"}};
  CpioWriter expected;
  AddStart(expected, {"mnt", "test/data"});
  expected.AddProgram("init", "#!/bin/sh\n");
  expected.AddProgram("test/data/deep/file", "data");
  expected.AddText("test/args", "--one two");
  expected.AddText("programs", "");
  EXPECT_THAT(GuestImage(parts_), IsOkAndHolds(std::move(expected).Finish()));
}

TEST_F(GuestImageTest, ListsTheProgramsAndTheirLinks) {
  parts_.programs = {{"bin/server", File("server", "one")},
                     {"test/data/client", File("client", "two")}};
  parts_.links = {{"sbin/mount.server", "server"}};
  CpioWriter expected;
  AddStart(expected);
  expected.AddProgram("bin/server", "one");
  expected.AddProgram("test/data/client", "two");
  expected.AddLink("sbin/mount.server", "/bin/server");
  expected.AddText("programs",
                   "program server\n"
                   "program client\n"
                   "link sbin/mount.server server\n");
  EXPECT_THAT(GuestImage(parts_), IsOkAndHolds(std::move(expected).Finish()));
}

TEST_F(GuestImageTest, ALinkToNoProgramIsAnError) {
  parts_.links = {{"sbin/mount.server", "server"}};
  EXPECT_THAT(GuestImage(parts_), StatusIs(absl::StatusCode::kInvalidArgument,
                                           HasSubstr("to server")));
}

TEST_F(GuestImageTest, TwoFilesForOnePlaceAreAnError) {
  parts_.files = {{"init", File("a", "a")}, {"init", File("b", "b")}};
  EXPECT_THAT(GuestImage(parts_), StatusIs(absl::StatusCode::kInvalidArgument,
                                           HasSubstr("two files for /init")));
}

TEST_F(GuestImageTest, AFileThatIsNotThereIsAnError) {
  parts_.files = {{"init", absl::StrCat(root_, "/none")}};
  EXPECT_THAT(GuestImage(parts_), StatusIs(absl::StatusCode::kNotFound));
}

TEST_F(GuestImageTest, AProgramComesWithTheLibrariesOfItsTree) {
  constexpr std::string_view kLibraries = "usr/lib/x86_64-linux-gnu";
  constexpr std::string_view kLoader = "/lib64/ld-linux-x86-64.so.2";
  std::string ours = SmallElf({"libours.so"}, kLoader);
  std::string debians = SmallElf({"libdebian.so", "libours.so"}, kLoader);
  File("sysroot/lib/x86_64-linux-gnu/ld-linux-x86-64.so.2", "loader");
  File("sysroot/usr/lib/x86_64-linux-gnu/libours.so", "ours");
  File("debian/usr/bin/tool", debians);
  File("debian/usr/lib/x86_64-linux-gnu/libdebian.so", "debian's");
  parts_.sysroot = absl::StrCat(root_, "/sysroot");
  parts_.files = {{"bin/run", File("run", ours)}};
  parts_.debian_programs = {{"usr/bin/tool", absl::StrCat(root_, "/debian")}};
  CpioWriter expected;
  AddStart(expected);
  expected.AddProgram("bin/run", ours);
  expected.AddProgram(absl::StrCat(kLibraries, "/ld-linux-x86-64.so.2"),
                      "loader");
  expected.AddProgram(absl::StrCat(kLibraries, "/libours.so"), "ours");
  expected.AddText("programs", "");
  expected.AddProgram("usr/bin/tool", debians);
  expected.AddProgram(absl::StrCat(kLibraries, "/libdebian.so"), "debian's");
  EXPECT_THAT(GuestImage(parts_), IsOkAndHolds(std::move(expected).Finish()));
}

TEST_F(GuestImageTest, ALibraryThatTheTreeLacksIsAnError) {
  parts_.files = {{"test/run", File("run", SmallElf({"libnone.so"}))}};
  EXPECT_THAT(GuestImage(parts_),
              StatusIs(absl::StatusCode::kNotFound,
                       HasSubstr("test/run needs libnone.so")));
}

class MakeGuestImageTest : public GuestImageTest {
 protected:
  // Runs the program with `options` and its two needed ones.
  ScriptOutcome Make(std::vector<std::string> options) const {
    options.insert(options.begin(),
                   {"--sysroot", root_, "--out", absl::StrCat(root_, "/out")});
    absl::StatusOr<ScriptOutcome> outcome =
        RunScript(ScriptPathFromEnv("MAKE_GUEST_IMAGE"), options, {});
    EXPECT_THAT(outcome, IsOk());
    return outcome.ok() ? *outcome : ScriptOutcome{.exit_code = -1};
  }
};

TEST_F(MakeGuestImageTest, PlacesFilesByOptionAndByName) {
  ScriptOutcome outcome =
      Make({"--file", absl::StrCat("init=", File("i", "init")), "--text",
            "test/args=--a=b c", File("some/run.sh", "script"),
            File("guest_bin/helper", "helper")});
  ASSERT_EQ(outcome.exit_code, 0) << outcome.output;
  CpioWriter expected;
  AddStart(expected);
  expected.AddProgram("init", "init");
  expected.AddProgram("tests/run.sh", "script");
  expected.AddProgram("bin/helper", "helper");
  expected.AddText("test/args", "--a=b c");
  expected.AddText("programs", "");
  ASSERT_OK_AND_ASSIGN(std::string image,
                       ReadFileToString(absl::StrCat(root_, "/out")));
  EXPECT_THAT(MarginGunzip(image), IsOkAndHolds(std::move(expected).Finish()));
}

TEST_F(MakeGuestImageTest, RefusesAFileWithoutAPlace) {
  ScriptOutcome outcome = Make({File("notes.txt", "notes")});
  EXPECT_EQ(outcome.exit_code, 1);
  EXPECT_THAT(outcome.output, HasSubstr("notes.txt is neither"));
  EXPECT_THAT(ReadFileToString(absl::StrCat(root_, "/out")),
              StatusIs(absl::StatusCode::kNotFound));
}

TEST_F(MakeGuestImageTest, RefusesAnOptionItDoesNotKnow) {
  ScriptOutcome outcome = Make({"--files", "a=b"});
  EXPECT_EQ(outcome.exit_code, 1);
  EXPECT_THAT(outcome.output, HasSubstr("no option --files"));
}

}  // namespace
}  // namespace dcfs
