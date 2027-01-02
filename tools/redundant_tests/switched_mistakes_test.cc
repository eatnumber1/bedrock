// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Tests and not proofs: no proof was tried. The mistakes are found by regular
// expressions in a text of any length, and RE2 is another program's code.
#include "tools/redundant_tests/switched_mistakes.h"

#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "absl/strings/str_cat.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::testing::ElementsAre;
using ::testing::EndsWith;
using ::testing::IsEmpty;
using ::testing::IsSupersetOf;

std::vector<SwitchedMistake> Numbered(std::string_view text) {
  std::vector<SwitchedMistake> mistakes = FindMistakes(text);
  int number = 0;
  for (SwitchedMistake &mistake : mistakes) mistake.number = ++number;
  return mistakes;
}

std::vector<std::string> Described(std::string_view text) {
  std::vector<std::string> described;
  for (const SwitchedMistake &mistake : FindMistakes(text)) {
    described.push_back(Describe(text, mistake));
  }
  return described;
}

// The texts of the pieces of the statement that begins on `line`.
std::vector<std::string> Statement(std::string_view text, int line) {
  std::vector<std::string> pieces;
  for (auto [start, end] : StatementAt(text, line)) {
    pieces.emplace_back(text.substr(start, end - start));
  }
  return pieces;
}

TEST(StatementAtTest, IsTheStatementWithoutTheStatementsInIt) {
  constexpr std::string_view kText =
      "void F() {\n"
      "  return Call([] {\n"
      "    a();\n"
      "  }, {.x = \"y;\"},\n"
      "  2);\n"
      "}\n"
      "int b = 3;\n";
  EXPECT_THAT(Statement(kText, 2),
              ElementsAre("return Call([] {", "}, {.x = \"y;\"},\n  2);"));
  EXPECT_THAT(Statement(kText, 5), ElementsAre("2);"));
  // The body of a function ends what begins it.
  EXPECT_THAT(Statement(kText, 1), ElementsAre("void F() {", "}"));
  EXPECT_THAT(Statement("int a", 1), ElementsAre("int a"));
  // A `;` in brackets ends no statement, and a brace may have no end.
  EXPECT_THAT(Statement("for (a; b; c) d;", 1),
              ElementsAre("for (a; b; c) d;"));
  EXPECT_THAT(Statement("void F() {", 1), ElementsAre("void F() {"));
  EXPECT_THAT(Statement(kText, 9), IsEmpty());
}

TEST(FindMistakesTest, FindsAPlaceForEachKind) {
  EXPECT_THAT(
      Described("if (a > f(b,\n     c)) {\n  x = 7;\n  while (y) z.Do(y);\n"
                "  return !z;\n}\n"),
      ElementsAre("line 1: `a > f(b, c)` is always false",
                  "line 1: `a > f(b, c)` is always true",
                  "line 1: `a > f(b, c)` is another when both are equal",
                  "line 3: `x = 7;` does not run", "line 3: `7` is one more",
                  "line 4: `while (y)` stops after its first turn",
                  "line 4: `y` is always false",
                  "line 5: `return !z;` returns the default of its type",
                  "line 5: `!z` is the opposite"));
}

TEST(FindMistakesTest, FindsTheStatementsThatCanBeLeftOut) {
  EXPECT_THAT(Described("{\n  Do();\n  a->b.Do(c);\n  ++d;\n  continue;\n"
                        "  RETURN_IF_ERROR(e);\n  ASSIGN_OR_RETURN(f, g);\n"
                        "  CO_ASSIGN_OR_RETURN(f, g);\n"
                        "  int h = i;\n}\n"),
              ElementsAre("line 2: `Do();` does not run",
                          "line 3: `a->b.Do(c);` does not run",
                          "line 4: `++d;` does not run",
                          "line 5: `continue;` does not run",
                          "line 6: `RETURN_IF_ERROR(e);` does not run"));
}

TEST(FindMistakesTest, AStatementStandsBehindAnotherOrABracket) {
  EXPECT_THAT(Described("Do();"), IsEmpty());
  EXPECT_THAT(Described("{\n  a =\n  Do();\n}"),
              ElementsAre("line 2: `a = Do();` does not run"));
  EXPECT_THAT(Described("{\n  int a =\n  Do();\n}"), IsEmpty());
  EXPECT_THAT(Described("int F(int a) const = 0;"), IsEmpty());
}

TEST(FindMistakesTest, FindsLoops) {
  EXPECT_THAT(
      Described("for (auto a : b) c;\nfor (;;) d;\ndo {\n"
                "} while (std::e);\nfor (f"),
      ElementsAre("line 1: `for (auto a : b)` stops after its first "
                  "turn",
                  "line 1: `for (auto a : b)` leaves out its first turn",
                  "line 4: `std::e` is always false"));
}

TEST(FindMistakesTest, FindsLiterals) {
  EXPECT_THAT(
      Described("f(\"a\"\n  \"b\", 'c', \"\", R\"(x|y(?:z|w))\");"),
      ElementsAre("line 1: `\"a\" \"b\"` is empty",
                  "line 2: `'c'` is another character",
                  "line 2: `R\"(x|y(?:z|w))\"` is empty",
                  "line 2: `R\"(x|y(?:z|w))\"` has one alternative less",
                  "line 2: `R\"(x|y(?:z|w))\"` has one alternative less",
                  "line 2: `R\"(x|y(?:z|w))\"` has one alternative less",
                  "line 2: `R\"(x|y(?:z|w))\"` has one alternative "
                  "less"));
  // The quotes in a raw string with a name are no ends of others.
  EXPECT_THAT(Described("f(R\"re(\")\"'b')re\");"),
              ElementsAre("line 1: `R\"re(\")\"'b')re\"` is empty"));
  // What is constant ends with its block.
  EXPECT_THAT(Described("constexpr int F() {}\nint b = 5;"),
              ElementsAre("line 2: `5` is one more"));
}

TEST(FindMistakesTest, FindsFlagsThatNothingElseBinds) {
  EXPECT_THAT(Described("f(A1 |\n  B_, C2 | D1);"),
              ElementsAre("line 1: `A1 | B_` has one flag less",
                          "line 1: `A1 | B_` has one flag less",
                          "line 2: `C2 | D1` has one flag less",
                          "line 2: `C2 | D1` has one flag less"));
  EXPECT_THAT(Described("int a = A1 | B1;\nreturn b | C1 | D1;"),
              ElementsAre("line 1: `A1 | B1` has one flag less",
                          "line 1: `A1 | B1` has one flag less",
                          "line 2: `return b | C1 | D1;` returns the default "
                          "of its type",
                          "line 2: `C1 | D1` has one flag less",
                          "line 2: `C1 | D1` has one flag less"));
  EXPECT_THAT(Described("f(~A1 | B1, A1 | B1 & C1, a | B1, A1 || B1,\n"
                        "  a == A1 | B1, A1 |  // c\n  B1);"),
              IsEmpty());
  EXPECT_THAT(Described("constexpr int a = A1 | B1;"), IsEmpty());
}

TEST(FindMistakesTest, TakesEachOperandOfAChainOfOneOperator) {
  EXPECT_THAT(
      Described("return a && (b || c) && d;"),
      ElementsAre(
          "line 1: `return a && (b || c) && d;` returns the default of its "
          "type",
          "line 1: `a && (b || c) && d` is the opposite",
          "line 1: `a` is always true", "line 1: `(b || c)` is always true",
          "line 1: `d` is always true"));
  EXPECT_THAT(
      Described("return a || b;"),
      ElementsAre("line 1: `return a || b;` returns the default of its type",
                  "line 1: `a || b` is the opposite",
                  "line 1: `a` is always false",
                  "line 1: `b` is always false"));
  EXPECT_THAT(Described("return a || b && c;"),
              ElementsAre("line 1: `return a || b && c;` returns the default "
                          "of its type",
                          "line 1: `a || b && c` is the opposite"));
}

TEST(FindMistakesTest, TakesEachOperandOfWhatIsAssigned) {
  EXPECT_THAT(Described("bool a = b < c ||\n  F([] { d; });\n"),
              ElementsAre("line 1: `b < c` is always false",
                          "line 1: `b < c` is another when both are equal",
                          "line 1: `F([] { d; })` is always false"));
  EXPECT_THAT(
      Described("{\n  a |= b && c;\n}"),
      ElementsAre("line 2: `a |= b && c;` does not run",
                  "line 2: `b` is always true", "line 2: `c` is always true"));
  constexpr auto kOthers = std::to_array<std::string_view>({
      "bool a = b;",
      "bool a = b || c && d;",
      "using A = B &&;",
      "constexpr bool kA = b && c;",
      "A &operator=(A &&a) = default;",
      "bool a = b && c",
  });
  for (std::string_view other : kOthers) {
    EXPECT_THAT(Described(other), IsEmpty()) << other;
  }
  // A bracket or another variable ends it, but not a template's argument.
  constexpr auto kEnds = std::to_array<std::string_view>({
      "A a = {.b = c && F<d, e>()};",
      "bool a = c && F<d, e>(), g = h;",
      "void A(bool b = c && F<d, e>());",
  });
  for (std::string_view value : kEnds) {
    EXPECT_THAT(Described(value),
                ElementsAre("line 1: `c` is always true",
                            "line 1: `F<d, e>()` is always true"))
        << value;
  }
  // Only what is before the sign of a choice is a condition.
  EXPECT_THAT(Described("a = b || c ? d : e;"),
              ElementsAre("line 1: `b || c` is always false",
                          "line 1: `b || c` is always true"));
}

TEST(FindMistakesTest, AConditionIsWhatFollowsADeclaration) {
  EXPECT_THAT(
      Described("if (int b = f(); b) {}\nif (int a = f()) {}\n"),
      ElementsAre("line 1: `b` is always false", "line 1: `b` is always true"));
}

TEST(FindMistakesTest, FindsTheConditionOfAChoice) {
  constexpr auto kChoices = std::to_array<std::string_view>({
      "return a == b ? c : d;",
      "f(c, a == b ? c : d);",
      "e << (a == b ? c : d);",
      "int e = a == b\n  ? c : d;",
      "e << a == b ? c : d;",
      "return f(g ? c : d) ? a == b ? c : d : e;",
  });
  for (std::string_view choice : kChoices) {
    EXPECT_THAT(Described(choice),
                IsSupersetOf({"line 1: `a == b` is always false",
                              "line 1: `a == b` is always true"}))
        << choice;
  }
  EXPECT_EQ(FindMistakes("f(a\n  ? c : d);")[0].last_line, 1);
  EXPECT_THAT(Described("a[f(b, 0x1)] ? c : d;"),
              ElementsAre("line 1: `a[f(b, 0x1)]` is always false",
                          "line 1: `a[f(b, 0x1)]` is always true"));
}

TEST(FindMistakesTest, FindsNoneWhereACompilerWouldRefuseIt) {
  EXPECT_THAT(Described("constexpr int kA = 5;\n"
                        "constexpr char kC[] =\n    \"c\";\n"
                        "constexpr auto kD = To({\n    {.a = \"a\", .b = 3},\n"
                        "    {.a = \"b\", .b = F(4)},\n});\n"
                        "#define B 6\n"
                        "#include \"d.h\"\n"
                        "virtual int F(int a) const = 0;\n"
                        "// if (c) return !d;\n"
                        "auto e = \"\";\n"
                        "return {};\n"
                        "if (h"),
              IsEmpty());
}

TEST(FindMistakesTest, ALineThatACommentEndsStaysAsItIs) {
  EXPECT_THAT(Described("f(\"a|\"  // c\n  \"b\")"),
              ElementsAre("line 1: `\"a|\" // c \"b\"` is empty"));
  EXPECT_THAT(Described("if (a <  // b\n    c) {}\n"),
              ElementsAre("line 1: `a < // b c` is always false",
                          "line 1: `a < // b c` is always true"));
}

// What a program may use, which these tests do not look at.
constexpr PlantedLimits kLimits = {.cpu_seconds = 5};

// Each kind alone, as it is planted.
struct Planted {
  std::string_view code;
  // Which of the mistakes that are found.
  size_t mistake;
  std::string_view planted;
};

class WithOneSwitchTest : public ::testing::TestWithParam<Planted> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(WithOneSwitchTest, IsTheMistakeOrTheCode) {
  std::vector<SwitchedMistake> mistakes = Numbered(GetParam().code);
  ASSERT_LT(GetParam().mistake, mistakes.size());
  mistakes = {mistakes[GetParam().mistake]};
  constexpr int kNumber = 9;
  mistakes[0].number = kNumber;
  EXPECT_THAT(WithSwitches(GetParam().code, mistakes, kLimits),
              EndsWith(absl::StrCat("#line 1\n", GetParam().planted)));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Kinds, WithOneSwitchTest,
    ::testing::Values(
        Planted{"if (a < b)", 2, "if ( (IsPlanted_(9) ? (a <= b) : (a < b)) )"},
        Planted{"if (a >=\nb)", 2,
                "if ( (IsPlanted_(9) ? (a > b) : (a >=\nb)) )"},
        Planted{"return a;", 0, "{ if (IsPlanted_(9)) return {}; return a; }"},
        Planted{"return !a;", 1,
                "return (IsPlanted_(9) != static_cast<bool>(!a));"},
        Planted{"f(\"a\")", 0, "f((IsPlanted_(9) ? \"\" : \"a\"))"},
        Planted{"f('a')", 0, "f((IsPlanted_(9) ? '\\1' : 'a'))"},
        Planted{"f(\"a|b\")", 1, "f((IsPlanted_(9) ? \"b\" : \"a|b\"))"},
        Planted{"f(\"a|\"\n\"b\")", 1,
                "f((IsPlanted_(9) ? \"\" \"b\" : \"a|\"\n\"b\"))"},
        Planted{"f(\"a|b\")", 2, "f((IsPlanted_(9) ? \"a\" : \"a|b\"))"},
        Planted{"f(\"a|b|c\")", 2, "f((IsPlanted_(9) ? \"a|c\" : \"a|b|c\"))"},
        Planted{"f(A1 |\nB1 | C1)", 0,
                "f((IsPlanted_(9) ? B1 | C1 : A1 |\nB1 | C1))"},
        Planted{"f(A1 |\nB1 | C1)", 1,
                "f((IsPlanted_(9) ? A1 | C1 : A1 |\nB1 | C1))"},
        Planted{"f(A1 |\nB1 | C1)", 2,
                "f((IsPlanted_(9) ? A1 | B1 : A1 |\nB1 | C1))"},
        Planted{"while (a) b;", 0,
                "for (int turn9_ = 0;  (a) && (!IsPlanted_(9) || turn9_++ == "
                "0);) b;"},
        Planted{"for (a : b) c;", 0,
                "for (int turn9_ = 0; a : b) if (!IsPlanted_(9) || turn9_++ == "
                "0) c;"},
        Planted{"for (a : b) c;", 1,
                "for (int turn9_ = 0; a : b) if (!IsPlanted_(9) || turn9_++ != "
                "0) c;"}));

TEST(WithSwitchesTest, BothMistakesOfALoopHaveTheirCount) {
  std::string_view text = "for (a : b) c;";
  EXPECT_THAT(WithSwitches(text, Numbered(text), kLimits),
              EndsWith("#line 1\n"
                       "for (int turn1_ = 0, turn2_ = 0; a : b) if "
                       "(!IsPlanted_(2) || turn2_++ != 0) if (!IsPlanted_(1) "
                       "|| turn1_++ == 0) c;"));
}

TEST(WithSwitchesTest, PutsAMistakeInsideAnother) {
  std::string_view text = "if (a && 3) {\n  b();\n}\n";
  std::string switched = WithSwitches(text, Numbered(text), kLimits);
  EXPECT_THAT(switched,
              EndsWith("#line 1\n"
                       "if ( (!IsPlanted_(1) && ( (IsPlanted_(2) || ( "
                       "(IsPlanted_(3) || (a )) && (IsPlanted_(4) || ( "
                       "(3 + (IsPlanted_(5) ? 1 : 0)))) )) )) ) {\n"
                       "  if (!IsPlanted_(6)) { b(); }\n}\n"));
}

TEST(WithSwitchesTest, LeavesOutOneThatOnlyLapsOverAnother) {
  std::string_view text = "abcdef";
  constexpr size_t kFour = 4;
  std::vector<SwitchedMistake> mistakes = {
      {.kind = MistakeKind::kDropped, .start = 0, .end = kFour, .number = 1},
      {.kind = MistakeKind::kDropped,
       .start = 2,
       .end = text.size(),
       .number = 2}};
  EXPECT_THAT(WithSwitches(text, mistakes, kLimits),
              EndsWith("if (!IsPlanted_(1)) { abcd }ef"));
}

}  // namespace
}  // namespace bedrock
