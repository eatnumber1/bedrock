// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/proof/stable_names.h"

#include <string_view>

#include "gtest/gtest.h"

namespace bedrock {
namespace {

TEST(NumberNamesInOrderTest, EachNameCountsFromOne) {
  EXPECT_EQ(NumberNamesInOrder("@.str = constant i8 1\n"
                               "@.str.517.9340 = constant i8 2\n"
                               "@.str.12 = constant i8 3\n"
                               "@f.12 = global ptr @.str.12\n"
                               "@g = global ptr @.str.517.9340\n"),
            "@.str = constant i8 1\n"
            "@.str.1 = constant i8 2\n"
            "@.str.2 = constant i8 3\n"
            "@f.1 = global ptr @.str.2\n"
            "@g = global ptr @.str.1\n");
}

TEST(NumberNamesInOrderTest, AQuotedNameHasItsNumberInTheQuotes) {
  EXPECT_EQ(NumberNamesInOrder("  call void @\"f$_0.10903\"(ptr %38), !dbg !7\n"
                               "  call void @\"f$_0\"(ptr %38)\n"),
            "  call void @\"f$_0.1\"(ptr %38), !dbg !7\n"
            "  call void @\"f$_0\"(ptr %38)\n");
}

TEST(NumberNamesInOrderTest, AComdatHasTheNameOfItsGlobal) {
  EXPECT_EQ(NumberNamesInOrder("$f.30 = comdat any\n"
                               "$f.20 = comdat any\n"
                               "define void @f.20() comdat {\n"),
            "$f.1 = comdat any\n"
            "$f.2 = comdat any\n"
            "define void @f.2() comdat {\n");
}

TEST(NumberNamesInOrderTest, TypesCountForThemselves) {
  EXPECT_EQ(
      NumberNamesInOrder("%struct.S.7 = type { i32 }\n"
                         "%\"class.std::array.9\" = type { %struct.S.7 }\n"
                         "@struct.S.5 = global %struct.S.7 undef\n"),
      "%struct.S.1 = type { i32 }\n"
      "%\"class.std::array.1\" = type { %struct.S.1 }\n"
      "@struct.S.1 = global %struct.S.1 undef\n");
}

// A local value and its label, an intrinsic, a string, and a name that ends in
// a number of its own.
TEST(NumberNamesInOrderTest, TheRestStays) {
  constexpr std::string_view kRest =
      "  %x.12 = call i64 @llvm.thing.12(i64 %38)\n"
      "  br label %if.end.40\n"
      "if.end.40:\n"
      "@s = constant [10 x i8] c\"@.str.12\\0A\\00\"\n"
      "@block_2757 = global double 1.5\n";
  EXPECT_EQ(NumberNamesInOrder(kRest), kRest);
}

}  // namespace
}  // namespace bedrock
