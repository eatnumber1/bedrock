// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What the check of type names finds in two files whose types clash
// (testonly/shared_name_1.cc and shared_name_2.cc).
#include "tools/type_names/type_names.h"

#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/container/btree_set.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/whole_file.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "tools/script_test.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;
using ::testing::AllOf;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::SizeIs;
using ::testing::StartsWith;

// The names of files that the file at $`variable` lists.
absl::StatusOr<std::vector<std::string>> NamesIn(const std::string &variable) {
  ASSIGN_OR_RETURN(std::string names,
                   ReadFileToString(::dcfs::ScriptEnv(variable)));
  return absl::StrSplit(names, '\n', absl::SkipWhitespace());
}

auto AreTheClashesOfTheFixture() {
  return ElementsAre(AllOf(StartsWith("bedrock::Clash has "),
                           HasSubstr("4 bytes at tools/type_names/testonly/"
                                     "shared_name_1.cc:"),
                           HasSubstr("8 bytes at tools/type_names/testonly/"
                                     "shared_name_2.cc:")),
                     StartsWith("bedrock::ClashingEnum has "),
                     StartsWith("bedrock::ClashingTypedef has "),
                     StartsWith("bedrock::Pair<bedrock::OnlyAnArgument> has "));
}

// No proof, and none tried: the debug information is clang's.
TEST(TypeNamesTest, FindsOnlyTheTypesThatTheLinkerMixesUp) {
  ASSERT_OK_AND_ASSIGN(std::vector<std::string> objects, NamesIn("OBJECTS"));
  std::string program = ::dcfs::ScriptPathFromEnv("TYPE_NAMES");
  std::string out = absl::StrCat(testing::TempDir(), "/types");
  std::vector<std::string> command = {
      program, ::dcfs::ScriptPathFromEnv("DWARFDUMP"), out};
  absl::c_copy(objects, std::back_inserter(command));
  ASSERT_OK_AND_ASSIGN(ProgramRun run,
                       RunProgram(program, command, Capture::kOutput));
  ASSERT_EQ(run.wait_status, 0) << run.output;
  ASSERT_OK_AND_ASSIGN(std::string lines, ReadFileToString(out));
  ASSERT_OK_AND_ASSIGN(absl::btree_set<DefinedType> types, ParseTypes(lines));
  EXPECT_THAT(SharedNames(types), AreTheClashesOfTheFixture());
}

// No proof, and none tried: it reads what steps of the build have written.
TEST(TypeNamesTest, TheRuleListsWhatATargetLinks) {
  ASSERT_OK_AND_ASSIGN(std::vector<std::string> lists, NamesIn("TYPE_LISTS"));
  // One is among the `deps` of the target, and one its implementation_deps.
  EXPECT_THAT(lists, SizeIs(2));
  absl::btree_set<DefinedType> types;
  for (const std::string &list : lists) {
    ASSERT_OK_AND_ASSIGN(std::string lines, ReadFileToString(list));
    ASSERT_OK_AND_ASSIGN(absl::btree_set<DefinedType> more, ParseTypes(lines));
    types.merge(more);
  }
  EXPECT_THAT(SharedNames(types), AreTheClashesOfTheFixture());
}

// No proof, and none tried: it starts the program.
TEST(TypeNamesTest, AnObjectThatCannotBeReadIsAnError) {
  std::string program = ::dcfs::ScriptPathFromEnv("TYPE_NAMES");
  for (const std::vector<std::string> &arguments :
       std::vector<std::vector<std::string>>{
           {},
           {::dcfs::ScriptPathFromEnv("DWARFDUMP"), "out", "no/such/object"},
           {"no/such/program", "out", "no/such/object"}}) {
    std::vector<std::string> command = {program};
    command.insert(command.end(), arguments.begin(), arguments.end());
    ASSERT_OK_AND_ASSIGN(ProgramRun run,
                         RunProgram(program, command, Capture::kOutput));
    EXPECT_NE(run.wait_status, 0) << run.output;
    EXPECT_THAT(run.output, HasSubstr("type_names: "));
  }
}

// No proof, and none tried: a dump is text of any length.
TEST(TypeNamesTest, ReadsTheTextOfADump) {
  // Each struct whose name starts with Hidden can have no other file name it.
  constexpr std::string_view kDump = R"dump(object.o:	file format elf64-x86-64

0x01: DW_TAG_compile_unit
        DW_AT_language	(DW_LANG_C_plus_plus_14)

0x02:   DW_TAG_structure_type
          DW_AT_name	("Generated")
          DW_AT_byte_size	(0x04)
          DW_AT_decl_file	("/proc/self/cwd/bazel-out/k8-opt/bin/a/b.h")
          DW_AT_decl_line	(7)

0x03:   DW_TAG_union_type
          DW_AT_name	("Elsewhere")
          DW_AT_byte_size	(0x04)
          DW_AT_decl_file	("bazel-out/c.h")
          DW_AT_decl_line	(none)

0x04:   DW_TAG_structure_type
          DW_AT_name	("NoFile")
          DW_AT_byte_size	(0xzz)
          DW_AT_decl_file	(none)

0x05:   DW_TAG_enumeration_type
          DW_AT_name	("NoSize")

0x06:   DW_TAG_structure_type
          DW_AT_name	("Declared<Generated>")
          DW_AT_declaration	(true)

0x1c:     DW_TAG_template_type_parameter
            DW_AT_type	(0x02 "Generated")

0x1e:   DW_TAG_structure_type
          DW_AT_name	("Declared")
          DW_AT_declaration	(true)

0x1d:   DW_TAG_typedef
          DW_AT_type	(0x02 "Generated")
          DW_AT_name	("Alias")

0x07:   DW_TAG_structure_type
          DW_AT_name	("(unnamed struct at a.cc:1:1)")
          DW_AT_byte_size	(0x04)

0x08:   DW_TAG_class_type
          DW_AT_name	("(lambda at a.cc:2:1)")
          DW_AT_byte_size	(0x01)

0x09:   DW_TAG_inlined_subroutine

0x0a:     DW_TAG_structure_type
            DW_AT_name	("HiddenInACall")
            DW_AT_byte_size	(0x04)

0x0b:     NULL

0x1a:   DW_TAG_lexical_block

0x1b:     DW_TAG_structure_type
            DW_AT_name	("HiddenInABlock")
            DW_AT_byte_size	(0x04)

0x0c:   DW_TAG_structure_type
          DW_AT_name	("HiddenPack<(lambda at a.cc:2:1)>")
          DW_AT_byte_size	(0x04)

0x0d:     DW_TAG_GNU_template_parameter_pack
            DW_AT_name	("Ts")

0x0e:       DW_TAG_template_type_parameter
              DW_AT_type	(0x08 "(lambda at a.cc:2:1)")

0x0f:   DW_TAG_structure_type
          DW_AT_name	("HiddenValue<&function>")
          DW_AT_byte_size	(0x04)

0x10:     DW_TAG_template_value_parameter
            DW_AT_type	(0x08 "(lambda at a.cc:2:1)")

0x11:   DW_TAG_structure_type
          DW_AT_byte_size	(0x04)

0x12:   DW_TAG_structure_type
          DW_AT_name	("Container")
          DW_AT_byte_size	(0x04)

0x13:     DW_TAG_typedef
            DW_AT_type	(0x11 "structure ")
            DW_AT_name	("value_type")

0x14:   DW_TAG_typedef
          DW_AT_type	(0xff)
          DW_AT_name	("OfNothing")

0x15 is no entry
0xzz: DW_TAG_structure_type
          DW_AT_name	("NoOffset")
          DW_AT_byte_size	(0x04)
0x16:

0x17: DW_TAG_compile_unit
        DW_AT_language	(DW_LANG_C11)

0x18:   DW_TAG_structure_type
          DW_AT_name	("HiddenInC")
          DW_AT_byte_size	(0x04)
)dump";
  EXPECT_EQ(FormatTypes(TypesOf(kDump)),
            "Container\t\t0\t4\n"
            "Elsewhere\tbazel-out/c.h\t0\t4\n"
            "Generated\ta/b.h\t7\t4\n"
            "NoFile\t\t0\t0\n");
}

// No proof, and none tried: the list is text of any length.
TEST(TypeNamesTest, WhatIsNoListIsRefused) {
  EXPECT_THAT(ParseTypes("a\tb.h\t1\t2\n"),
              IsOkAndHolds(ElementsAre(DefinedType{
                  .name = "a", .file = "b.h", .line = 1, .size = 2})));
  for (std::string_view lines : {"a\tb.h\t1\n", "a\tb.h\tx\t2\n"}) {
    EXPECT_THAT(ParseTypes(lines), StatusIs(absl::StatusCode::kInvalidArgument))
        << lines;
  }
}

}  // namespace
}  // namespace bedrock
