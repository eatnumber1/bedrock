// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Every program a Debian tree is used for finds its libraries inside the
// tree (closure_check.h). No proof: glibc's loader finds them.
//   --tree         the tree's directory
//   --programs     space-separated tree paths of the programs to check
//   --all_elf      "1": every ELF program in usr/bin and usr/sbin too
//   --extra_dirs   space-separated tree directories added to the library path
//   --objects      space-separated specs (closure_check.h, SharedObjects) of
//                  the objects programs dlopen
#include <string>
#include <vector>

#include "absl/strings/str_join.h"
#include "absl/strings/str_split.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/test_argument.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "third_party/debian/closure_check.h"

namespace dcfs {
namespace {

std::vector<std::string> Words(const std::string &name) {
  return absl::StrSplit(TestArgument(name), ' ', absl::SkipEmpty());
}

TEST(ClosureTreeTest, NoProgramResolvesOutsideTheTree) {
  std::string tree = TestArgumentPath("tree");
  ASSERT_FALSE(tree.empty());
  std::vector<std::string> programs = Words("programs");
  if (TestArgument("all_elf") == "1") {
    ASSERT_OK_AND_ASSIGN(std::vector<std::string> all, ElfPrograms(tree));
    programs.insert(programs.end(), all.begin(), all.end());
  }
  ASSERT_FALSE(programs.empty());
  for (const std::string &spec : Words("objects")) {
    ASSERT_OK_AND_ASSIGN(std::vector<std::string> objects,
                         SharedObjects(tree, spec));
    ASSERT_FALSE(objects.empty()) << spec;
    programs.insert(programs.end(), objects.begin(), objects.end());
  }
  std::vector<std::string> extra_dirs = Words("extra_dirs");
  std::vector<std::string> all_problems;
  for (const std::string &program : programs) {
    ASSERT_OK_AND_ASSIGN(std::vector<std::string> problems,
                         Problems(tree, program, extra_dirs));
    all_problems.insert(all_problems.end(), problems.begin(), problems.end());
  }
  EXPECT_THAT(all_problems, testing::IsEmpty())
      << absl::StrJoin(all_problems, "\n");
}

}  // namespace
}  // namespace dcfs
