// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Debian's own dpkg-deb, with which dpkg unpacks a package, reads what the rule
// deb_package makes: //tools/deb:example.
//
// No proof, and none tried: that is another program.
#include "tools/deb/deb.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "bedrock/status.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/test_argument.h"
#include "bedrock/whole_file.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace dcfs {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;
using ::testing::AllOf;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::MatchesRegex;

// Runs a program of Debian's in `directory`, which has to succeed: what it
// prints.
absl::StatusOr<std::string> OutputOf(std::string_view program,
                                     std::vector<std::string> arguments,
                                     std::string_view directory = {}) {
  std::string path = TestArgumentPath(program);
  arguments.insert(arguments.begin(), path);
  absl::StatusOr<ProgramRun> run =
      RunProgram(path, arguments, Capture::kOutput, {.directory = directory});
  if (!run.ok()) return run.status();
  if (run->wait_status != 0) return InternalErrorBuilder() << run->output;
  return run->output;
}

TEST(DebTest, DpkgDebReadsItsControlFiles) {
  EXPECT_THAT(OutputOf("dpkg_deb", {"--field", TestArgumentPath("example")}),
              // 2 files of a part of a KiB, and the directories: /, /etc,
              // /etc/example, /usr and /usr/bin.
              IsOkAndHolds("Package: example\n"
                           "Version: 1.2-3\n"
                           "Architecture: amd64\n"
                           "Maintainer: Some Body <somebody@example.com>\n"
                           "Section: misc\n"
                           "Priority: optional\n"
                           "Homepage: https://example.com\n"
                           "Depends: libc6 (>= 2.38), init-system-helpers\n"
                           "Description: one line\n"
                           " .\n"
                           " And a second paragraph,\n"
                           " of two lines.\n"
                           "Installed-Size: 7\n"));
  // The star is for one that can be executed.
  EXPECT_THAT(OutputOf("dpkg_deb", {"--info", TestArgumentPath("example")}),
              IsOkAndHolds(AllOf(HasSubstr(" conffiles"), HasSubstr(" md5sums"),
                                 HasSubstr(" *  postinst"))));
}

TEST(DebTest, EverythingIsOfRootAndOfOneTime) {
  ASSERT_OK_AND_ASSIGN(
      std::string contents,
      OutputOf("dpkg_deb", {"--contents", TestArgumentPath("example")}));
  auto line = [](std::string_view mode, std::string_view path) {
    return MatchesRegex(
        absl::StrCat(mode, " (root/root|0/0) +[0-9]+ 2000-01-01 00:00 ", path));
  };
  std::vector<std::string> lines =
      absl::StrSplit(contents, '\n', absl::SkipEmpty());
  EXPECT_THAT(
      lines,
      ElementsAre(line("drwxr-xr-x", "\\./"), line("drwxr-xr-x", "\\./etc/"),
                  line("drwxr-xr-x", "\\./etc/example/"),
                  line("-rw-r--r--", "\\./etc/example/example\\.conf"),
                  line("drwxr-xr-x", "\\./usr/"),
                  line("drwxr-xr-x", "\\./usr/bin/"),
                  line("-rwxr-xr-x", "\\./usr/bin/program")));
}

TEST(DebTest, TheUnpackedFilesHaveItsSums) {
  std::string root = absl::StrCat(::testing::TempDir(), "/root");
  ASSERT_THAT(OutputOf("dpkg_deb",
                       {"--raw-extract", TestArgumentPath("example"), root}),
              IsOk());
  EXPECT_THAT(ReadFileToString(absl::StrCat(root, "/usr/bin/program")),
              IsOkAndHolds("What a program would be.\n"));
  // Nothing of the conffile, which the administrator may change.
  EXPECT_THAT(
      OutputOf("md5sum", {"--check", "--strict", "DEBIAN/md5sums"}, root),
      IsOkAndHolds("usr/bin/program: OK\n"));
  EXPECT_THAT(ReadFileToString(absl::StrCat(root, "/DEBIAN/conffiles")),
              IsOkAndHolds("/etc/example/example.conf\n"));
}

TEST(WriteDebTest, TheOrderOfTheFilesMakesNoDifference) {
  DebFile first = {.path = "/a", .contents = "1"};
  DebFile second = {.path = "/b/c", .contents = "2"};
  ASSERT_OK_AND_ASSIGN(std::string deb, WriteDeb({.fields = {},
                                                  .files = {first, second},
                                                  .scripts = {{"prerm", "3"}},
                                                  .conffiles = {"/a"}}));
  EXPECT_THAT(WriteDeb({.fields = {},
                        .files = {second, first},
                        .scripts = {{"prerm", "3"}},
                        .conffiles = {"/a"}}),
              IsOkAndHolds(deb));
}

// Each file is rounded up to a KiB, and the root is one more.
TEST(WriteDebTest, TheInstalledSizeIsInKibibytes) {
  constexpr size_t kTwoKibibytesAndOne = 2049;
  DebPackage package;
  package.files = {
      {.path = "/a", .contents = std::string(kTwoKibibytesAndOne, 'a')},
      {.path = "/b", .contents = ""}};
  EXPECT_THAT(WriteDeb(package),
              IsOkAndHolds(HasSubstr("Installed-Size: 4\n")));
}

TEST(WriteDebTest, ALineOfSpacesIsAnEmptyOne) {
  DebPackage package;
  package.fields.emplace_back("Description", "one\n  \ntwo");
  EXPECT_THAT(WriteDeb(package),
              IsOkAndHolds(HasSubstr("Description: one\n .\n two\n")));
}

DebPackage WithFiles(const std::vector<std::string> &paths) {
  DebPackage package;
  for (const std::string &path : paths) {
    package.files.push_back({.path = path, .contents = ""});
  }
  return package;
}

DebPackage WithField(std::string name, std::string value) {
  DebPackage package;
  package.fields.emplace_back(std::move(name), std::move(value));
  return package;
}

DebPackage WithScript(std::string name) {
  DebPackage package;
  package.scripts.emplace_back(std::move(name), "");
  return package;
}

DebPackage WithConffile(std::string path) {
  DebPackage package = WithFiles({"/usr/a"});
  package.conffiles.push_back(std::move(path));
  return package;
}

TEST(WriteDebTest, APackageThatCannotBeIsAnError) {
  // source: tar(5): a name has 100 bytes, and here a dot before it.
  constexpr size_t kTarName = 100;
  std::string too_long = absl::StrCat("/", std::string(kTarName, 'a'));
  std::vector<std::pair<DebPackage, std::string>> wrong = {
      {WithFiles({"usr/a"}), "'usr/a'"},
      {WithFiles({""}), "''"},
      {WithFiles({"/usr/"}), "'/usr/'"},
      {WithFiles({"/usr/../a"}), "'/usr/../a'"},
      {WithFiles({"/./a"}), "'/./a'"},
      {WithFiles({"/a", "/a"}), "Two files at /a"},
      {WithFiles({"/a", "/a/b"}), "Both a file and a directory: /a"},
      {WithFiles({"/a\nb"}), "'/a\nb'"},
      {WithFiles({"/a "}), "'/a '"},
      {WithFiles({too_long}), too_long},
      {WithScript("control"), "Two files at /control"},
      {WithField("", "text"), "''"},
      {WithField("Depends", ""), "'Depends'"},
      {WithConffile("/etc/a"), "conffile: /etc/a"},
      {WithConffile("/usr/"), "conffile: /usr/"}};
  for (const auto &[package, message] : wrong) {
    EXPECT_THAT(WriteDeb(package), StatusIs(absl::StatusCode::kInvalidArgument,
                                            HasSubstr(message)));
  }
}

}  // namespace
}  // namespace dcfs
