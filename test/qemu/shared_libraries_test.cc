// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "test/qemu/shared_libraries.h"

#include <elf.h>

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/container/btree_set.h"
#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/strings/str_cat.h"
#include "bedrock/span_of.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "test/qemu/small_elf.h"
#include "tools/script_test.h"

namespace dcfs {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;
using ::testing::ElementsAre;
using ::testing::Field;
using ::testing::HasSubstr;
using ::testing::IsEmpty;

TEST(NeededLibrariesTest, AreThoseOfTheDynamicSection) {
  EXPECT_THAT(NeededLibraries(SmallElf({"liba.so.1", "libb.so.2"})),
              IsOkAndHolds(ElementsAre("liba.so.1", "libb.so.2")));
  EXPECT_THAT(NeededLibraries(SmallElf({})), IsOkAndHolds(IsEmpty()));
}

TEST(NeededLibrariesTest, AFileThatIsNoElf64HasNone) {
  EXPECT_THAT(NeededLibraries("no program"), IsOkAndHolds(IsEmpty()));
  EXPECT_THAT(NeededLibraries(std::string(sizeof(Elf64_Ehdr), 'a')),
              IsOkAndHolds(IsEmpty()));
  std::string other = SmallElf({"liba.so.1"});
  other[EI_CLASS] = ELFCLASS32;
  EXPECT_THAT(NeededLibraries(other), IsOkAndHolds(IsEmpty()));
}

TEST(NeededLibrariesTest, ATableOutsideTheFileIsAnError) {
  std::string file = SmallElf({"liba.so.1"});
  auto header = Load<Elf64_Ehdr>(file);

  EXPECT_THAT(NeededLibraries(std::string_view(file).substr(
                  0, file.size() - sizeof(Elf64_Shdr))),
              StatusIs(absl::StatusCode::kInvalidArgument));

  std::string changed = file;
  Elf64_Ehdr no_sections = header;
  no_sections.e_shoff = file.size() + 1;
  Store(std::span<char>(changed), no_sections);
  EXPECT_THAT(NeededLibraries(changed),
              StatusIs(absl::StatusCode::kInvalidArgument));

  changed = file;
  size_t dynamic_at = header.e_shoff + sizeof(Elf64_Shdr);
  auto dynamic =
      Load<Elf64_Shdr>(std::span<const char>(file).subspan(dynamic_at));
  dynamic.sh_offset = file.size();
  Store(std::span<char>(changed).subspan(dynamic_at), dynamic);
  EXPECT_THAT(NeededLibraries(changed),
              StatusIs(absl::StatusCode::kInvalidArgument));

  changed = file;
  size_t strings_at = dynamic_at + sizeof(Elf64_Shdr);
  auto strings =
      Load<Elf64_Shdr>(std::span<const char>(file).subspan(strings_at));
  strings.sh_offset = file.size();
  Store(std::span<char>(changed).subspan(strings_at), strings);
  EXPECT_THAT(NeededLibraries(changed),
              StatusIs(absl::StatusCode::kInvalidArgument,
                       HasSubstr("name past the file's end")));
}

TEST(InterpreterTest, IsTheLoaderThatTheFileNames) {
  EXPECT_THAT(Interpreter(SmallElf({}, "/lib64/loader.so")),
              IsOkAndHolds("/lib64/loader.so"));
  EXPECT_THAT(Interpreter(SmallElf({"liba.so.1"})), IsOkAndHolds(std::nullopt));
  EXPECT_THAT(Interpreter("no program"), IsOkAndHolds(std::nullopt));
}

TEST(InterpreterTest, ASegmentOutsideTheFileIsAnError) {
  std::string file = SmallElf({}, "/lib64/loader.so");
  auto header = Load<Elf64_Ehdr>(file);
  header.e_phoff = file.size();
  Store(std::span<char>(file), header);
  EXPECT_THAT(Interpreter(file), StatusIs(absl::StatusCode::kInvalidArgument));
}

constexpr std::string_view kDirectories[] = {"lib", "usr/lib"};

class LibraryClosureTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ASSERT_OK_AND_ASSIGN(tree_, ScriptNewDirectory("tree"));
    Add("lib/loader.so", "loader");
    Add("lib/liba.so", SmallElf({"libc.so"}));
    Add("usr/lib/libb.so", SmallElf({"libc.so", "liba.so"}));
    Add("usr/lib/libc.so", SmallElf({}, "/lib64/loader.so"));
    Add("usr/lib/liba.so", "the second of its name");
  }

  void Add(std::string_view path, std::string_view contents) const {
    ASSERT_THAT(ScriptWriteFile(absl::StrCat(tree_, "/", path), contents),
                IsOk());
  }

  std::string tree_;
  absl::btree_set<std::string> found_;
};

TEST_F(LibraryClosureTest, HasEachLibraryOnce) {
  std::vector<LibraryNeed> needs;
  ASSERT_THAT(
      AddNeeds("a program", SmallElf({"libb.so"}, "/lib64/loader.so"), needs),
      IsOk());
  EXPECT_THAT(LibraryClosure(tree_, kDirectories, needs, found_),
              IsOkAndHolds(ElementsAre(
                  Field("path", &SharedLibrary::path, "lib/loader.so"),
                  Field("path", &SharedLibrary::path, "usr/lib/libb.so"),
                  Field("path", &SharedLibrary::path, "lib/liba.so"),
                  Field("path", &SharedLibrary::path, "usr/lib/libc.so"))));
  EXPECT_THAT(LibraryClosure(tree_, kDirectories, needs, found_),
              IsOkAndHolds(IsEmpty()));
}

TEST_F(LibraryClosureTest, ALibraryThatIsNotInTheTreeIsAnError) {
  EXPECT_THAT(
      LibraryClosure(tree_, kDirectories,
                     {{.wanter = "a program", .library = "libd.so"}}, found_),
      StatusIs(absl::StatusCode::kNotFound,
               HasSubstr("a program needs libd.so")));
}

}  // namespace
}  // namespace dcfs
