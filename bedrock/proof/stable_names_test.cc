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

// Of two types with the same members, llvm-link keeps the first that it sees:
// cpu_set_t became __sigset_t when other code included that.
// No proof: the function is two regular expressions over a text, and crux has
// no stand-in for RE2. None was tried.
TEST(NumberNamesInOrderTest, ATypeHasOnlyItsNumber) {
  constexpr std::string_view kNumbered =
      "%struct.1 = type { [16 x i64] }\n"
      "%\"struct.2\" = type { %struct.1 }\n"
      "%struct.3 = type { ptr }\n"
      "@struct.S.1 = global %struct.1 undef\n";
  EXPECT_EQ(NumberNamesInOrder("%struct.cpu_set_t = type { [16 x i64] }\n"
                               "%\"class.std::array.9\" = type "
                               "{ %struct.cpu_set_t }\n"
                               "%union.U.7 = type { ptr }\n"
                               "@struct.S.5 = global "
                               "%struct.cpu_set_t undef\n"),
            kNumbered);
  EXPECT_EQ(NumberNamesInOrder("%struct.__sigset_t = type { [16 x i64] }\n"
                               "%\"class.std::array\" = type "
                               "{ %struct.__sigset_t }\n"
                               "%union.U = type { ptr }\n"
                               "@struct.S.5 = global "
                               "%struct.__sigset_t undef\n"),
            kNumbered);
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
