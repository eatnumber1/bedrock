// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/proof/narrow_integers.h"

#include <string_view>

#include "gtest/gtest.h"

namespace bedrock {
namespace {

TEST(NarrowIntegersTest, ALoadIsOfAByteThatIsThenCut) {
  // The new value has a name, so the numbers of the others stay in order.
  EXPECT_EQ(WidenNarrowIntegers("  %3 = load i2, ptr %2, align 8, !tbaa !5\n"
                                "  %\"a b\" = load i7, ptr %2\n"),
            "  %wide.1 = load i8, ptr %2, align 8, !tbaa !5\n"
            "  %3 = trunc i8 %wide.1 to i2\n"
            "  %wide.2 = load i8, ptr %2\n"
            "  %\"a b\" = trunc i8 %wide.2 to i7\n");
}

TEST(NarrowIntegersTest, AStoreIsOfAByteWhoseOtherBitsAreZero) {
  // -2 of 2 bits is 2: the instruction says so, no constant is computed here.
  EXPECT_EQ(WidenNarrowIntegers("  store i2 -2, ptr %5, align 8\n"
                                "  store i3 %4, ptr %5, align 8\n"),
            "  %wide.1 = zext i2 -2 to i8\n"
            "  store i8 %wide.1, ptr %5, align 8\n"
            "  %wide.2 = zext i3 %4 to i8\n"
            "  store i8 %wide.2, ptr %5, align 8\n");
}

TEST(NarrowIntegersTest, ATypeThatHoldsOneHoldsAByte) {
  EXPECT_EQ(
      WidenNarrowIntegers(
          "%frame = type { ptr, ptr, %other.i2, i2, [4 x i3] }\n"
          "  %1 = alloca { ptr, i2 }, align 8\n"
          "  %2 = getelementptr inbounds nuw { ptr, i2 }, ptr %1, i64 0, i2 "
          "%x\n"),
      "%frame = type { ptr, ptr, %other.i2, i8, [4 x i8] }\n"
      "  %1 = alloca { ptr, i8 }, align 8\n"
      "  %2 = getelementptr inbounds nuw { ptr, i8 }, ptr %1, i64 0, i2 %x\n");
}

TEST(NarrowIntegersTest, AVectorKeepsItsBits) {
  // Its elements lie bit by bit, so wider ones would move what follows.
  EXPECT_EQ(WidenNarrowIntegers(
                "%a = type { i8, <4 x i2>, i8, i2 }\n"
                "%b = type <{ ptr, i2, <{ i3, [4 x <4 x i2>] }>, i2 }>\n"
                "%\"A<{ i2\" = type { %\"B<{ i2\", i2 }\n"),
            "%a = type { i8, <4 x i2>, i8, i8 }\n"
            "%b = type <{ ptr, i8, <{ i8, [4 x <4 x i2>] }>, i8 }>\n"
            "%\"A<{ i2\" = type { %\"B<{ i2\", i8 }\n");
}

TEST(NarrowIntegersTest, TheRestStaysAsItIs) {
  constexpr std::string_view kRest =
      "@text = constant [22 x i8] c\"alloca { ptr, i2 } {\\00\"\n"
      "  %1 = load i1, ptr %0\n"
      "  %2 = load i32, ptr %0\n"
      "  %3 = load volatile i2, ptr %0\n"
      "  store i8 1, ptr %0\n"
      "  %4 = and i2 %3, 1\n"
      "  switch i2 %4, label %5 [ i2 0, label %6 ]\n"
      "no newline";
  EXPECT_EQ(WidenNarrowIntegers(kRest), kRest);
}

}  // namespace
}  // namespace bedrock
