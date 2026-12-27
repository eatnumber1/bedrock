// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The tree of Debian packages that xfstests runs on in a guest
// (:trixie_xfstests_tree) is complete. The packages are a closure resolved
// from the names in trixie_packages.bzl, so a new build of one that needs one
// more library would otherwise only show up as a program that does not start
// in the guest. Every library that an ELF file of the tree needs is in it, and
// so is each program that xfstests' common/config cannot do without, or that
// the generic tests call most. Environment, from BUILD.bazel: TREE.
#include <elf.h>
#include <sys/stat.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/container/flat_hash_set.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "test/qemu/test_environment_value.h"
#include "tools/script_test.h"

namespace dcfs {
namespace {

using ::testing::Contains;
using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::StartsWith;

// Paths from the tree's root, with /usr merged: the image adds /bin, /sbin,
// /lib and /lib64 as links into usr/.
constexpr std::string_view kRequired[] = {
    "usr/bin/bash",       "usr/bin/bc",
    "usr/bin/chattr",     "usr/bin/df",
    "usr/bin/diff",       "usr/bin/find",
    "usr/bin/findmnt",    "usr/bin/fio",
    "usr/bin/gawk",       "usr/bin/getfacl",
    "usr/bin/getfattr",   "usr/bin/grep",
    "usr/bin/lsattr",     "usr/bin/md5sum",
    "usr/bin/mount",      "usr/bin/perl",
    "usr/bin/sed",        "usr/bin/setfacl",
    "usr/bin/setfattr",   "usr/bin/stat",
    "usr/bin/timeout",    "usr/bin/umount",
    "usr/bin/xargs",      "usr/sbin/dmsetup",
    "usr/sbin/mkfs",      "usr/sbin/mkfs.btrfs",
    "usr/sbin/mkfs.ext4", "usr/sbin/mkfs.xfs",
    "usr/sbin/xfs_io",    "usr/lib/x86_64-linux-gnu/ld-linux-x86-64.so.2",
};

// The Elf64_* structure at `offset` of an ELF file.
template <typename T>
absl::StatusOr<T> At(std::string_view elf, uint64_t offset) {
  if (offset > elf.size() || elf.size() - offset < sizeof(T)) {
    return DataLossErrorBuilder() << "an ELF file cut short";
  }
  return Load<T>(std::span<const char>(elf).subspan(offset));
}

absl::StatusOr<Elf64_Shdr> Section(std::string_view elf,
                                   const Elf64_Ehdr &header, uint64_t index) {
  return At<Elf64_Shdr>(elf, header.e_shoff + (index * sizeof(Elf64_Shdr)));
}

// The library names in the dynamic section `section`, whose strings are in the
// section `strings`.
absl::StatusOr<std::vector<std::string>> NeededIn(std::string_view elf,
                                                  const Elf64_Shdr &section,
                                                  const Elf64_Shdr &strings) {
  std::vector<std::string> names;
  for (uint64_t at = 0; at < section.sh_size; at += sizeof(Elf64_Dyn)) {
    ASSIGN_OR_RETURN(Elf64_Dyn entry,
                     At<Elf64_Dyn>(elf, section.sh_offset + at));
    if (entry.d_tag != DT_NEEDED) continue;
    uint64_t start = strings.sh_offset + entry.d_un.d_val;
    size_t end = elf.find('\0', start);
    if (end == std::string_view::npos) {
      return DataLossErrorBuilder() << "a library's name cut short";
    }
    names.emplace_back(elf.substr(start, end - start));
  }
  return names;
}

// The names of the libraries that the file `data` needs (DT_NEEDED); none if
// it is no ELF64 file.
absl::StatusOr<std::vector<std::string>> Needed(std::string_view data) {
  std::vector<std::string> names;
  if (!data.starts_with(std::string_view(ELFMAG, SELFMAG))) return names;
  ASSIGN_OR_RETURN(Elf64_Ehdr header, At<Elf64_Ehdr>(data, 0));
  if (header.e_ident[EI_CLASS] != ELFCLASS64) return names;
  for (uint64_t i = 0; i < header.e_shnum; ++i) {
    ASSIGN_OR_RETURN(Elf64_Shdr section, Section(data, header, i));
    if (section.sh_type != SHT_DYNAMIC) continue;
    ASSIGN_OR_RETURN(Elf64_Shdr strings,
                     Section(data, header, section.sh_link));
    ASSIGN_OR_RETURN(std::vector<std::string> in_section,
                     NeededIn(data, section, strings));
    names.insert(names.end(), in_section.begin(), in_section.end());
  }
  return names;
}

// What is wrong with the file or link at `path`, for a tree with files and
// links of the names `present`: a link to nothing, or libraries that it needs.
absl::StatusOr<std::vector<std::string>> ProblemsOf(
    const std::string &path, const absl::flat_hash_set<std::string> &present) {
  absl::StatusOr<struct stat> found = syscalls::stat(path);
  if (absl::IsNotFound(found.status())) {
    return std::vector<std::string>{" links to nothing"};
  }
  RETURN_IF_ERROR(found.status());
  std::vector<std::string> problems;
  if (!S_ISREG(found->st_mode)) return problems;
  ASSIGN_OR_RETURN(std::string data, ReadFileToString(path));
  ASSIGN_OR_RETURN(std::vector<std::string> needed, Needed(data),
                   _ << "in " << path);
  for (const std::string &library : needed) {
    if (!present.contains(library)) {
      problems.push_back(absl::StrCat(" needs ", library));
    }
  }
  return problems;
}

// What is wrong with the tree at `root`: ProblemsOf each of its files, and the
// `required` programs that are missing.
absl::StatusOr<std::vector<std::string>> Problems(
    const std::string &root, std::span<const std::string_view> required) {
  ASSIGN_OR_RETURN(std::vector<std::string> paths, ListTree(root));
  absl::flat_hash_set<std::string> present;
  for (const std::string &path : paths) {
    present.insert(path.substr(path.rfind('/') + 1));
  }
  std::vector<std::string> problems;
  for (const std::string &path : paths) {
    ASSIGN_OR_RETURN(std::vector<std::string> of_path,
                     ProblemsOf(path, present));
    for (const std::string &problem : of_path) {
      problems.push_back(absl::StrCat(path.substr(root.size() + 1), problem));
    }
  }
  for (std::string_view program : required) {
    if (!absl::c_linear_search(paths, absl::StrCat(root, "/", program))) {
      problems.push_back(absl::StrCat(program, " is missing"));
    }
  }
  return problems;
}

TEST(XfstestsTreeTest, HasEveryLibraryAndProgram) {
  ASSERT_OK_AND_ASSIGN(std::vector<std::string> problems,
                       Problems(TestEnvironmentValue("TREE"), kRequired));
  EXPECT_THAT(problems, IsEmpty());
}

// The check itself, on small trees with bash from the real one, which needs
// libc and its terminal library.
class ProblemsTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_OK_AND_ASSIGN(tree_, ScriptNewDirectory("tree"));
    Copy("usr/bin/bash");
    Copy("usr/lib/x86_64-linux-gnu/libc.so.6");
  }

  // Copies the real tree's file `path`, or what it links to, to the same path.
  void Copy(const std::string &path) {
    ASSERT_OK_AND_ASSIGN(std::string data,
                         ReadFileToString(absl::StrCat(
                             TestEnvironmentValue("TREE"), "/", path)));
    ASSERT_THAT(ScriptWriteFile(absl::StrCat(tree_, "/", path), data),
                absl_testing::IsOk());
  }

  std::string tree_;
};

TEST_F(ProblemsTest, ALibraryThatIsNotThereIsNamed) {
  EXPECT_THAT(Problems(tree_, std::array{std::string_view("usr/bin/bash")}),
              absl_testing::IsOkAndHolds(
                  Contains(StartsWith("usr/bin/bash needs libtinfo.so"))));
}

TEST_F(ProblemsTest, WithTheLibraryThereBashIsComplete) {
  Copy("usr/lib/x86_64-linux-gnu/libtinfo.so.6");
  Copy("usr/lib/x86_64-linux-gnu/ld-linux-x86-64.so.2");
  EXPECT_THAT(Problems(tree_, std::array{std::string_view("usr/bin/bash")}),
              absl_testing::IsOkAndHolds(IsEmpty()));
}

TEST_F(ProblemsTest, AMissingProgramAndALinkToNothingAreNamed) {
  Copy("usr/lib/x86_64-linux-gnu/libtinfo.so.6");
  Copy("usr/lib/x86_64-linux-gnu/ld-linux-x86-64.so.2");
  ASSERT_THAT(syscalls::symlink("nothing", tree_ + "/usr/bin/link"),
              absl_testing::IsOk());
  EXPECT_THAT(
      Problems(tree_, std::array{std::string_view("usr/sbin/mkfs")}),
      absl_testing::IsOkAndHolds(ElementsAre("usr/bin/link links to nothing",
                                             "usr/sbin/mkfs is missing")));
}

TEST_F(ProblemsTest, AnElfFileCutShortIsAnError) {
  ASSERT_OK_AND_ASSIGN(std::string data,
                       ReadFileToString(tree_ + "/usr/bin/bash"));
  ASSERT_THAT(
      ScriptWriteFile(tree_ + "/usr/bin/bash", data.substr(0, data.size() / 2)),
      absl_testing::IsOk());
  EXPECT_THAT(Problems(tree_, {}),
              absl_testing::StatusIs(absl::StatusCode::kDataLoss,
                                     testing::HasSubstr("cut short")));
}

}  // namespace
}  // namespace dcfs
