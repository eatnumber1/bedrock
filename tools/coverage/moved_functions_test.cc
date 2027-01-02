// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/coverage/moved_functions.h"

#include <string>
#include <string_view>
#include <vector>

#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::SizeIs;

// The lines of `text`, each with `mark`.
std::string Marked(char mark, std::string_view text) {
  std::string lines;
  for (std::string_view line : absl::StrSplit(text, '\n')) {
    absl::StrAppend(&lines, std::string(1, mark), line, "\n");
  }
  return lines;
}

// The diff of a file with these lines, which have their marks.
std::string FileDiff(std::string_view name, std::string_view lines) {
  return absl::StrCat("diff --git a/", name, " b/", name, "\nindex 1..2 100644",
                      "\n--- a/", name, "\n+++ b/", name, "\n@@ -1,9 +1,9 @@\n",
                      lines);
}

std::vector<std::string> Moved(std::string_view diff) {
  std::vector<std::string> moved;
  for (const MovedFunction &each : MovedFunctionsOf(diff)) {
    moved.push_back(absl::StrCat(each.name, " ", each.old_file, ":",
                                 each.old_line, " ", each.file, ":",
                                 each.first_line, "-", each.last_line));
  }
  return moved;
}

// What is found if the text `before` of a.cc becomes the text `after` of b.cc.
std::vector<std::string> Becomes(std::string_view before,
                                 std::string_view after) {
  return Moved(absl::StrCat(FileDiff("a.cc", Marked('-', before)),
                            FileDiff("b.cc", Marked('+', after))));
}

constexpr std::string_view kBody = "int F(int x) {\n  return x;\n}";

// No proof: crux-llvm cannot run RE2, which reads the text. None was tried.
TEST(MovedFunctionsTest, HaveTheSameTokensInAnotherPlace) {
  EXPECT_THAT(Becomes("// Old.\nint F(int x) { return x; }",
                      "\n// New.\nint F(\n    int x) {  // One.\n"
                      "  return x;\n}\n"),
              ElementsAre("F a.cc:2 b.cc:3-6"));
  EXPECT_THAT(Moved(FileDiff("a.cc", absl::StrCat(Marked('-', kBody),
                                                  Marked(' ', "int G();"),
                                                  Marked('+', kBody)))),
              ElementsAre("F a.cc:1 a.cc:2-4"));
  for (std::string_view other :
       {"int F(int x) { return y; }", "int F(int y) { return x; }",
        "int G(int x) { return x; }", "long F(int x) { return x; }",
        "int F(int x) { return x; ; }"}) {
    EXPECT_THAT(Becomes(kBody, other), IsEmpty()) << other;
  }
  // What a literal holds is no white space and no comment.
  for (std::string_view literal : {R"("a b")", R"("a  b")", R"("a//b")", "'}'",
                                   "R\"(a\n  b)\"", "R\"(a\n   b)\""}) {
    std::string text = absl::StrCat("auto F() { return ", literal, "; }");
    EXPECT_THAT(Becomes(text, text), SizeIs(1)) << text;
    EXPECT_THAT(Becomes(text, "auto F() { return \"ab\"; }"), IsEmpty());
    EXPECT_THAT(Becomes(text, "auto F() { return \"a   b\"; }"), IsEmpty());
  }
}

// No proof: crux-llvm cannot run RE2, which reads the text. None was tried.
TEST(MovedFunctionsTest, EachBodyThatIsGoneStandsForOneThatIsNew) {
  std::string gone = FileDiff("a.cc", Marked('-', kBody));
  std::string first = FileDiff("b.cc", Marked('+', kBody));
  std::string second = FileDiff("c.cc", Marked('+', kBody));
  // A copy is new if its original stays.
  EXPECT_THAT(Moved(first), IsEmpty());
  EXPECT_THAT(Moved(FileDiff("a.cc", Marked(' ', kBody)) + first), IsEmpty());
  // git gives a line of the next function as the one that went.
  std::string slid =
      FileDiff("a.cc", absl::StrCat(Marked(' ', "template <int N>"),
                                    Marked('-', "int G() {}\ntemplate <int N>"),
                                    Marked(' ', kBody)));
  EXPECT_THAT(
      Moved(slid + FileDiff("b.cc", Marked('+', absl::StrCat("template <int N>",
                                                             "\n", kBody)))),
      IsEmpty());
  // The place that is named is the one that it left.
  EXPECT_THAT(Moved(FileDiff("0.cc", Marked(' ', kBody)) + gone + first),
              ElementsAre("F a.cc:1 b.cc:1-3"));
  EXPECT_THAT(Moved(gone + first + second), ElementsAre("F a.cc:1 b.cc:1-3"));
  EXPECT_THAT(
      Moved(FileDiff("d.cc", Marked('-', kBody)) + gone + first + second),
      ElementsAre("F d.cc:1 b.cc:1-3", "F a.cc:1 c.cc:1-3"));
  // The one with a line that is not new was there before.
  EXPECT_THAT(
      Moved(first + FileDiff("d.cc", absl::StrCat(Marked('-', "int F(int x)"),
                                                  Marked('+', "int F(int x) "),
                                                  Marked(' ',
                                                         "{\n  return x;"
                                                         "\n}")))),
      ElementsAre("F d.cc:1 d.cc:1-4"));
}

// No proof: crux-llvm cannot run RE2, which reads the text. None was tried.
TEST(MovedFunctionsTest, StayInTheirNamespace) {
  auto in = [](std::string_view name) {
    return absl::StrCat("namespace ", name, " {\nint A();\n", kBody, "\n}\n");
  };
  EXPECT_THAT(Becomes(in("a::b"), in("a::b")), SizeIs(1));
  EXPECT_THAT(Becomes(in("a"), in("b")), IsEmpty());
  EXPECT_THAT(Becomes(in("a"), kBody), IsEmpty());
  // A brace that closes none is passed over.
  EXPECT_THAT(Becomes(absl::StrCat("}\n", kBody), kBody), SizeIs(1));
  // One that is closed is around nothing.
  EXPECT_THAT(Becomes(kBody, absl::StrCat("namespace a {\n}\n", kBody)),
              SizeIs(1));
}

// The compiler may take another text, or none.
// No proof: crux-llvm cannot run RE2, which reads the text. None was tried.
TEST(MovedFunctionsTest, HaveNoConditionOfThePreprocessor) {
  auto under = [](std::string_view condition) {
    return absl::StrCat(condition, "\n", kBody, "\n#endif\n");
  };
  for (std::string_view condition : {"#if A", "#ifdef A", "# ifndef A"}) {
    EXPECT_THAT(Becomes(under(condition), kBody), IsEmpty()) << condition;
    EXPECT_THAT(Becomes(kBody, under(condition)), IsEmpty()) << condition;
  }
  EXPECT_THAT(Becomes(under("#ifndef A_H_"), kBody), SizeIs(1));
  EXPECT_THAT(Becomes(absl::StrCat(under("#if A"), kBody), kBody), SizeIs(1));
  EXPECT_THAT(Becomes("#define A {\\\n  (\nint F() {}", "int F() {}"),
              SizeIs(1));
  EXPECT_THAT(Becomes(absl::StrCat("#endif\n", kBody), kBody), SizeIs(1));
  constexpr std::string_view kWithin = "int F() {\n#define A 1\n  return A;\n}";
  EXPECT_THAT(Becomes(kWithin, kWithin), IsEmpty());
}

// No proof: crux-llvm cannot run RE2, which reads the text. None was tried.
TEST(MovedFunctionsTest, AreFunctions) {
  for (std::string_view none :
       {"constexpr int kA[] = {1, 2};", "struct S {\n  int a = 0;\n};",
        "class ALIGNED(8) C {\n  int G() { return 1; }\n};",
        "auto kF = [](int x) { return x; };", "int G(int x);", "enum E { kA };",
        "int F() {"}) {
    EXPECT_THAT(Becomes(none, none), IsEmpty()) << none;
  }
  // Each ends at the brace of its body, and the next is another.
  for (std::string_view one :
       {"C::C(int a) : a_{a}, b_{1} {\n}", "void C::F(D d = {}) const {\n}",
        "bool operator==(const C &a, const C &b) {\n  return true;\n}",
        "struct stat StatOf(int fd) {\n  if (fd) {\n  }\n  return {};\n}",
        "extern \"C\" {\nint F() {\n}\n}"}) {
    std::string two = absl::StrCat(one, "\n", kBody);
    EXPECT_THAT(Becomes(two, two), SizeIs(2)) << one;
  }
  // The braces before the body are not all that is compared.
  for (std::string_view head :
       {"C::C() : a_{1}, b_{2}", "C::C() : a_{1}", "void F(D d = {})"}) {
    EXPECT_THAT(Becomes(absl::StrCat(head, " { G(); }"),
                        absl::StrCat(head, " { H(); }")),
                IsEmpty())
        << head;
  }
  EXPECT_THAT(Becomes("a::B C::~C() {}", "a::B C::~C() {}"),
              ElementsAre("C::~C a.cc:1 b.cc:1-1"));
}

// A line of a file's text may look like one of the diff's own.
// No proof: crux-llvm cannot run RE2, which reads the text. None was tried.
TEST(MovedFunctionsTest, ReadTheTextOfADiff) {
  std::string body = "int F() {\n  --- a;\n  +++ b;\n}";
  EXPECT_THAT(Moved("warning: a\n" + FileDiff("a.cc", Marked('-', body)) +
                    "\\ No newline at end of file\n" +
                    FileDiff("b c.cc\t", Marked('+', body))),
              ElementsAre("F a.cc:1 b c.cc:1-4"));
  // Lines that the diff leaves out count.
  EXPECT_THAT(Moved("diff --git a/a.cc b/b.cc\n--- a/a.cc\n+++ b/b.cc\n"
                    "@@ -5 +7 @@\n-int F() {}\n+int  F() {}\n"),
              ElementsAre("F a.cc:5 b.cc:7-7"));
}

}  // namespace
}  // namespace bedrock
