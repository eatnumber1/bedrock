// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Tests and not proofs: no proof was tried. What is read is found by regular
// expressions in a text of any length, and RE2 is another program's code.
#include "checks/test_cases.h"

#include <array>
#include <string>
#include <string_view>
#include <vector>

#include "absl/strings/str_cat.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace groundrules {
namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;

// Each pair as `FIRST SECOND`.
std::vector<std::string> NamesOf(const std::vector<AlikeCases> &alike) {
  std::vector<std::string> names;
  names.reserve(alike.size());
  for (const auto &[first, second] : alike) {
    names.push_back(absl::StrCat(first.name, " ", second.name));
  }
  return names;
}

// Two cases of one fixture with these bodies.
std::vector<TestCase> TwoCases(std::string_view a, std::string_view b) {
  return ReadTestCases(absl::StrCat("TEST_F(T, A) {\n", a, "\n}\n\nTEST_F(T, ",
                                    "B) {\n", b, "\n}\n"));
}

TEST(ReadTestCases, ReadsTheWordsOfEachBody) {
  std::vector<TestCase> cases = ReadTestCases(
      "// TEST(No, Comment) {}\n"
      "TEST(S, A) { /* f */ EXPECT_EQ(a->b, 1'000u); }\n"
      "TEST_P(\n    S, B) {\n  f(\"{ x\" \"y\", R\"(TEST(a, b) {)\", '}'); }\n"
      "int x = TEST(a, b);\n"
      "TYPED_TEST(S, C) {}\n"
      "TEST_F(S, D) { \"cut");
  ASSERT_EQ(cases.size(), 4U);
  EXPECT_EQ(absl::StrCat(cases[0].suite, " ", cases[0].name), "S A");
  EXPECT_THAT(cases[0].tokens, ElementsAre("EXPECT_EQ", "(", "a", "->", "b",
                                           ",", "1'000u", ")", ";"));
  EXPECT_THAT(cases[1].tokens,
              ElementsAre("f", "(", "\"{ x\" \"y\"", ",", "R",
                          "\"(TEST(a, b) {)\"", ",", "'}'", ")", ";"));
  EXPECT_THAT(cases[2].tokens, IsEmpty());
  std::vector<std::string> places;
  places.reserve(cases.size());
  for (const TestCase &test : cases) {
    places.push_back(absl::StrCat(test.line, " ", test.fixture));
  }
  EXPECT_THAT(places, ElementsAre("2 TEST", "3 TEST_P S", "7 TYPED_TEST S",
                                  "8 TEST_F S"));
}

TEST(DuplicateCases, AreThoseWithOneBody) {
  std::vector<TestCase> cases = ReadTestCases(
      "TEST(S, A) { f(1); }\n"
      "TEST(U, B) {\n  f(1);  // why\n}\n"
      "TEST(S, C) { f(2); }\n"
      "TEST_F(S, D) { f(1); }\n"
      "TEST_F(U, E) { f(1); }\n"
      "TEST(S, F) { f(1); }\n");
  EXPECT_THAT(NamesOf(DuplicateCases(cases)), ElementsAre("A B", "A F"));
  // Those are no variants of each other too, but C is one of A.
  EXPECT_THAT(NamesOf(VariantCases(cases)), ElementsAre("A C"));
}

struct Bodies {
  std::string_view a;
  std::string_view b;
};

TEST(VariantCases, DifferInWhatTheyDoWithOneExpectation) {
  constexpr auto kVariants = std::to_array<Bodies>({
      {.a = "f(1);", .b = "f(0x2);"},
      {.a = "f(\"a\");", .b = "f(\"b\" \"c\");"},
      {.a = "f('a');", .b = "f('b');"},
      {.a = "f(EIO);", .b = "f(ENOENT);"},
      {.a = "f(kA);", .b = "f(kB);"},
      {.a = "f(true);", .b = "f(false);"},
      {.a = "EXPECT_EQ(f(1), 3);", .b = "EXPECT_EQ(f(2), 3);"},
      {.a = "EXPECT_EQ(f(1, 2), 3);", .b = "EXPECT_EQ(f(2, 1), 3);"},
      {.a = "EXPECT_TRUE(f(1));", .b = "EXPECT_TRUE(f(2));"},
      {.a = "EXPECT_TRUE(StrContains(f(1), \"a\"));",
       .b = "EXPECT_TRUE(StrContains(f(2), \"a\"));"},
      {.a = "EXPECT_EQ(f(), 3) << 1;", .b = "EXPECT_EQ(f(), 3) << 2;"},
      {.a = "for (;;) { EXPECT_EQ(a, 3); f(1); }",
       .b = "for (;;) { EXPECT_EQ(a, 3); f(2); }"},
  });
  for (const auto &[a, b] : kVariants) {
    EXPECT_THAT(NamesOf(VariantCases(TwoCases(a, b))), ElementsAre("A B")) << a;
  }
}

TEST(VariantCases, AreNoneWithOtherExpectationsOrSteps) {
  constexpr auto kOthers = std::to_array<Bodies>({
      {.a = "EXPECT_EQ(f(1), 3);", .b = "EXPECT_EQ(f(2), 4);"},
      {.a = "ASSERT_THAT(f(1), Is(3));", .b = "ASSERT_THAT(f(2), Is(4));"},
      {.a = "{ EXPECT_EQ(f(1), 3); }", .b = "{ EXPECT_EQ(f(2), 4); }"},
      {.a = "EXPECT_TRUE(StrContains(f(1), \"a\"));",
       .b = "EXPECT_TRUE(StrContains(f(1), \"b\"));"},
      {.a = "EXPECT_TRUE(StartsWith(f(1), \"a\"));",
       .b = "EXPECT_TRUE(StartsWith(f(1), \"b\"));"},
      {.a = "EXPECT_TRUE(EndsWith(f(1), \"a\"));",
       .b = "EXPECT_TRUE(EndsWith(f(1), \"b\"));"},
      {.a = "f(1);", .b = "g(1);"},
      {.a = "f(1);", .b = "f(1, 2);"},
      {.a = "f(a);", .b = "f(b);"},
      {.a = "FAIL();", .b = "GTEST_SKIP();"},
      // A check that nothing closes.
      {.a = "EXPECT_EQ(1", .b = "EXPECT_TRUE(1"},
  });
  for (const auto &[a, b] : kOthers) {
    EXPECT_THAT(NamesOf(VariantCases(TwoCases(a, b))), IsEmpty()) << a;
  }
}

TEST(NeighbourCases, ExpectOtherThingsOfOneSetup) {
  constexpr auto kNeighbours = std::to_array<Bodies>({
      {.a = "auto a = f(); EXPECT_TRUE(a.b);",
       .b = "auto a = f(); EXPECT_TRUE(a.c);"},
      {.a = "if (x) { f(1); } EXPECT_EQ(a->b().c[0], 1);",
       .b = "if (x) { f(1); } EXPECT_EQ((a), g(2)); EXPECT_LT(a, 3);"},
      {.a = "f(); EXPECT_TRUE(a && (b));", .b = "f(); EXPECT_TRUE(!(b));"},
      {.a = "ASSERT_TRUE(f()); EXPECT_THAT(a, Is(1));",
       .b = "ASSERT_TRUE(f()); EXPECT_THAT(a, Is(2));"},
  });
  for (const auto &[a, b] : kNeighbours) {
    EXPECT_THAT(NamesOf(NeighbourCases(TwoCases(a, b))), ElementsAre("A B"))
        << a;
  }
}

TEST(NeighbourCases, AreNoneIfTheirChecksOrTheirSetupsDoOtherThings) {
  constexpr auto kOthers = std::to_array<Bodies>({
      {.a = "f(1); EXPECT_TRUE(a);", .b = "f(2); EXPECT_TRUE(b);"},
      {.a = "f(); EXPECT_TRUE(g(1));", .b = "f(); EXPECT_TRUE(g(2));"},
      {.a = "f(); EXPECT_TRUE(_g(1));", .b = "f(); EXPECT_TRUE(_g(2));"},
      {.a = "f(); EXPECT_TRUE(G());", .b = "f(); EXPECT_TRUE(H());"},
      {.a = "f(); EXPECT_TRUE(a.G());", .b = "f(); EXPECT_TRUE(a.H());"},
      {.a = "f(); EXPECT_EQ(1, a.G());", .b = "f(); EXPECT_EQ(2, a->G());"},
      {.a = "f(); EXPECT_TRUE(a); G(1)", .b = "f(); EXPECT_TRUE(b); G(1)"},
      {.a = "f(); EXPECT_EQ(a = 1, 1);", .b = "f(); EXPECT_EQ(a = 2, 2);"},
      {.a = "f(); EXPECT_EQ(++a, 1);", .b = "f(); EXPECT_EQ(a--, 2);"},
      {.a = "f(); EXPECT_EQ(A{1}, 1);", .b = "f(); EXPECT_EQ(A{2}, 2);"},
      {.a = "f(); EXPECT_TRUE(a); g();", .b = "f(); EXPECT_TRUE(b); g();"},
      {.a = "f(); ASSERT_TRUE(a);", .b = "f(); ASSERT_TRUE(b);"},
      {.a = "f(); g();", .b = "f();"},
      {.a = "EXPECT_TRUE(a);", .b = "EXPECT_TRUE(b);"},
      {.a = "f(); EXPECT_TRUE(a);", .b = "f(); EXPECT_TRUE(a);"},
  });
  for (const auto &[a, b] : kOthers) {
    EXPECT_THAT(NamesOf(NeighbourCases(TwoCases(a, b))), IsEmpty()) << a;
  }
}

}  // namespace
}  // namespace groundrules
