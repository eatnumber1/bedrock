// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Which structs of a linked program had another name, and how its text says so.
//
// No proof was tried, for the reason in ir_test.cc: each reads a program.
#include "bedrock/equivalence/twins.h"

#include <string>
#include <string_view>

#include "absl/strings/str_cat.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::Not;
using ::testing::Pair;

constexpr std::string_view kLinked = R"(; ModuleID = 'linked'
%struct.a = type { i32, %"class.b<c d>" }
%"class.b<c d>" = type { ptr, [2 x i8] }
%struct.opaque = type opaque
%struct.packed = type <{ i32 }>
%struct.same.3 = type { i64, i64 }
%struct.one = type { i8, i8 }
%struct.two = type { i8, i8 }

@variable = global %struct.a zeroinitializer
)";

// Each has the same members only if what it holds does, by whatever name.
constexpr std::string_view kFile = R"(
%struct.a = type { i32, %"class.b<c d>" }
%"class.b<c d>" = type { ptr, [2 x i8] }
%"struct.e f" = type { i32, %struct.inner }
%struct.inner = type { ptr, [2 x i8] }
%struct.unlike = type { i32, %struct.larger }
%struct.larger = type { ptr, [3 x i8] }
%struct.hidden = type opaque
%struct.loose = type { i32 }
%struct.same = type { i64, i64 }
%struct.same.7.base = type { i64, i64 }
%struct.three = type { i8, i8 }

@text = constant [32 x i8] c"
%struct.text = type { ptr, [2 x i8] }"
)";

TEST(TwinsTest, AreThoseWithTheSameMembersAndAnotherName) {
  TwinFinder finder(kLinked);
  finder.Add(kFile);
  finder.Add("%struct.g = type { ptr, [2 x i8] }\n");
  auto are_found =
      ElementsAre(Pair("class.b<c d>", ElementsAre("struct.g", "struct.inner")),
                  Pair("struct.a", ElementsAre("struct.e f")),
                  // Nothing says which of the two it is now.
                  Pair("struct.one", ElementsAre("struct.three")),
                  Pair("struct.two", ElementsAre("struct.three")));
  EXPECT_THAT(finder.twins(), are_found);
  EXPECT_THAT(TwinsIn(absl::StrCat(kLinked, TwinLines(finder.twins()))),
              are_found);
  // What llvm-link does with two files of C, and what program_text says of it.
  // A line about struct.lost finds no such struct (WrongProgramTest).
  ASSERT_OK_AND_ASSIGN(
      std::string text,
      ReadFileToString("bedrock/equivalence/twins_program.ll"));
  EXPECT_THAT(text, HasSubstr("%struct.kept = type { i32, i32 }"));
  EXPECT_THAT(text, Not(HasSubstr("%struct.lost")));
  EXPECT_THAT(TwinsIn(text),
              ElementsAre(Pair("struct.kept", ElementsAre("struct.lost"))));
  EXPECT_THAT(text, HasSubstr("source_filename = \"llvm-link\""));
  EXPECT_FALSE(NamesMayBeLost(text));
}

TEST(TwinsTest, MayBeLostInWhatWasLinkedAndNotRead) {
  for (std::string_view linker : {"llvm-link", "ld-temp.o"}) {
    std::string name = absl::StrCat("source_filename = \"", linker, "\"\n");
    EXPECT_TRUE(NamesMayBeLost(name));
    EXPECT_TRUE(NamesMayBeLost(absl::StrCat("; ModuleID = 'a'\n", name)));
    EXPECT_FALSE(NamesMayBeLost(absl::StrCat(name, kNamesWereRead)));
  }
  EXPECT_FALSE(NamesMayBeLost("source_filename = \"llvm-link.c\"\n"));
  EXPECT_FALSE(NamesMayBeLost("; source_filename = \"llvm-link\"\n"));
}

}  // namespace
}  // namespace bedrock
