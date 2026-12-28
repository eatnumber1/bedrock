// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What the reader of LLVM's text does with what it does not know. What it does
// know, equivalence_test.cc reads.
//
// No proof: one was tried (2026-12-28), that a line with one global is read,
// whatever its letter. crux-llvm stops where the name is put into
// absl::btree_map, which takes pointers for numbers.
#include "bedrock/equivalence/ir.h"

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "re2/re2.h"

namespace bedrock {
namespace {

using ::testing::ElementsAre;
using ::testing::HasSubstr;

std::string WithBody(std::string_view body) {
  return absl::StrCat("define i32 @f(i32 %a, ptr %p) {\nentry:\n  ", body,
                      "\n}\n");
}

TEST(ParseModuleTest, KeepsWhatMakesAResultUndefined) {
  ASSERT_OK_AND_ASSIGN(Module module,
                       ParseModule(WithBody("%b = add nsw i32 %a, 1\n"
                                            "  ret i32 %b")));
  const Instruction &add = module.functions.at("f").blocks[0].instructions[0];
  EXPECT_EQ(add.word, "add");
  EXPECT_TRUE(add.no_signed_wrap);
  EXPECT_FALSE(add.no_unsigned_wrap);
}

// Each kind of line and value, and nothing that the reader skips.
constexpr std::string_view kEach = R"(
%struct.a = type { i32, [2 x i8], ptr }
%"struct.b c" = type <{ i8, %struct.a }>
@number = global i32 -5
@text = constant [4 x i8] c"a\22\0Ab"
@bytes = constant [2 x i8] [i8 1, i8 2]
@zeros = global %struct.a zeroinitializer
@struct = global %struct.a { i32 1, [2 x i8] zeroinitializer, ptr @text }
@packed = global <{ i8, i16 }> <{ i8 1, i16 2 }>
@inside = global ptr getelementptr (%struct.a, ptr @zeros, i64 1, i32 1, i64 1)
@other = external global i32
declare void @g(ptr)
define i32 @f(i32 %a, ptr %p) {
entry:
  %x = alloca i32
  store i32 %a, ptr %x
  %b = load i32, ptr %x
  %c = add nsw i32 %b, 1
  %d = zext i32 %c to i64
  %e = icmp ult i64 %d, 7
  %f = getelementptr %struct.a, ptr %p, i64 0, i32 1
  %g = select i1 %e, ptr %f, ptr null
  %h = freeze i1 true
  call void @g(ptr undef)
  %i = call i32 @f(i32 %c, ptr %g)
  br i1 %h, label %"next one", label %last
"next one":
  switch i32 %i, label %last [ i32 1, label %never i32 2, label %last ]
never:
  unreachable
last:
  %j = phi i32 [ 0, %entry ], [ %i, %"next one" ], [ 1, %"next one" ]
  br label %end
end:
  ret i32 %j
}
define void @h() {
entry:
  ret void
}
)";

// Where each token of `text` is: a word with its mark, a text, or a mark.
std::vector<std::pair<size_t, size_t>> TokensOf(std::string_view text) {
  static const LazyRE2 kToken = {.pattern_ =
                                     R"re(([%@c]?"[^"]*"|[%@]?[-\w.]+|\S))re"};
  std::vector<std::pair<size_t, size_t>> tokens;
  std::string_view rest = text;
  std::string_view token;
  while (RE2::FindAndConsume(&rest, *kToken, &token)) {
    tokens.emplace_back(token.data() - text.data(), token.size());
  }
  return tokens;
}

// For people.
std::string Around(std::string_view text, size_t at) {
  constexpr size_t kLine = 30;
  size_t begin = at - std::min(at, kLine);
  return absl::StrCat(text.substr(begin, at - begin), " >>> ",
                      text.substr(at, kLine));
}

TEST(ParseModuleTest, ReadsEachKindOfLine) {
  ASSERT_OK_AND_ASSIGN(Module module, ParseModule(kEach));
  EXPECT_THAT(module.globals.at("text").bytes,
              ElementsAre('a', '"', '\n', 'b'));
  EXPECT_THAT(module.globals.at("packed").bytes, ElementsAre(1, 2, 0));
  EXPECT_THAT(module.globals.at("number").bytes,
              ElementsAre(0xfb, 0xff, 0xff, 0xff));
  EXPECT_EQ(module.globals.at("struct").addresses.at(8).name, "text");
  // One struct of 16 bytes, and 5 more to the second byte of the member.
  EXPECT_EQ(module.globals.at("inside").addresses.at(0).number, 21);
  EXPECT_EQ(SizeOf(module.structs.at("struct.b c")), 17);
  EXPECT_EQ(module.functions.at("f").blocks.size(), 5);
}

TEST(ParseModuleTest, AWrongTokenIsAnErrorWhereverItIs) {
  for (auto [begin, size] : TokensOf(kEach)) {
    std::string wrong(kEach);
    wrong.replace(begin, size, "^");
    EXPECT_FALSE(ParseModule(wrong).ok()) << Around(wrong, begin);
  }
}

TEST(ParseModuleTest, ATextThatEndsTooEarlyIsAnError) {
  size_t begin_of_last = kEach.rfind("define");
  for (auto [begin, size] : TokensOf(kEach)) {
    if (kEach.substr(0, begin).ends_with('\n') &&
        (begin <= kEach.find("define") || begin == begin_of_last)) {
      continue;
    }
    EXPECT_FALSE(ParseModule(kEach.substr(0, begin)).ok())
        << Around(kEach, begin);
  }
}

class UnknownTest : public testing::TestWithParam<std::string_view> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(UnknownTest, IsAnError) {
  absl::StatusOr<Module> module = ParseModule(WithBody(GetParam()));
  EXPECT_FALSE(module.ok());
  EXPECT_THAT(absl::StrCat(module.status()), HasSubstr("line 3"));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    ParseModuleTest, UnknownTest,
    testing::Values(
        "%b = fadd float 1.0, 2.0",
        "%b = atomicrmw add ptr %p, i32 1 seq_cst, align 4", "fence seq_cst",
        "%b = extractelement <4 x i32> zeroinitializer, i32 0",
        "%b = add i128 0, 1", "%b = icmp samesign ult i32 %a, 1",
        "%b = load i32, ptr %p, !invariant.load !5",
        "%b = load i32, ptr %p, align x", "%b = call i32 @f(i32 %a), !range !5",
        "%b = call range(i32 0, 5) i32 @f(i32 %a)",
        "%b = load volatile i32, ptr %p",
        "store atomic i32 1, ptr %p seq_cst, align 4", "ret float 1.5"));

TEST(ParseModuleTest, SkipsWhatChangesNothing) {
  // The last line has no end.
  ASSERT_OK_AND_ASSIGN(
      Module module,
      ParseModule("source_filename = \"a.c\"\n"
                  "%struct.hidden = type opaque\n"
                  "%struct.none = type {}\n"
                  "@a$b-c = private unnamed_addr constant i32 5, align 4\n"
                  "declare void @printed(ptr align(8), ...) #1\n"
                  "define internal i64 @f(ptr noundef align 8 %p) #0 {\n"
                  "entry: ; preds\n"
                  "  notail call void (ptr, ...) @printed(ptr %p) #2\n"
                  "  %a = load i32, ptr @a$b-c, align 4, !tbaa !5\n"
                  "  %b = zext nneg i32 %a to i64, !dbg !6\n"
                  "  %c = getelementptr inbounds i8, ptr %p, i64 poison\n"
                  "  ret i64 %b }\n"
                  "@away = external global [4 x i32]\n"
                  "@past = global ptr getelementptr inbounds (i8, ptr @away, "
                  "i64 17)\n"
                  "@code = global ptr getelementptr inbounds (i8, ptr @f, i64 "
                  "1)\n"
                  "@last = global i32 5"));
  EXPECT_TRUE(ParseModule("target triple = \"x\"").ok());
  EXPECT_TRUE(ParseModule("attributes #0 = { nounwind }").ok());
  // A function in a class.
  EXPECT_TRUE(
      ParseModule("$f = comdat any\n"
                  "define linkonce_odr void @f(ptr noundef nonnull align 4 "
                  "dereferenceable(8) %this) unnamed_addr #0 comdat align 2 {\n"
                  "entry:\n  ret void\n}\n")
          .ok());
  EXPECT_TRUE(module.globals.at("a$b-c").is_unnamed);
  EXPECT_EQ(module.functions.at("f").blocks[0].instructions.size(), 5);
  EXPECT_EQ(SizeOf(module.structs.at("struct.none")), 0);
  EXPECT_FALSE(module.structs.contains("struct.hidden"));
  TypeRef result = Known(module.functions.at("printed").result);
  EXPECT_EQ(SizeOf(result), 0);
  EXPECT_EQ(AlignmentOf(result), 1);
}

class WrongModuleTest : public testing::TestWithParam<std::string_view> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(WrongModuleTest, IsAnError) {
  EXPECT_FALSE(ParseModule(absl::StrCat("%struct.a = type { i32, [2 x i8] }\n"
                                        "@a = global i32 0\n",
                                        GetParam()))
                   .ok());
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    ParseModuleTest, WrongModuleTest,
    testing::Values(
        "%struct.b = type { %struct.c }", "%struct.b = type i32",
        "@b = global ptr @c", "@\"?b\" = global i32 0",
        "@\"?b\" = global i32 0\n@\"?c\" = global i32 0",
        "@\"\" = global i32 0", "@\"old:b\" = global i32 0", "b = global i32 0",
        "b = global i32 0\nc = ",
        // What a linker may put another in place of.
        "@b = weak constant i32 5",
        "define weak void @f() {\nentry:\n  ret void\n}",
        // Ranges that are not there, or have no number.
        "define i32 @f() {\nentry:\n  %b = load i32, ptr @a, !range !5\n"
        "  ret i32 %b\n}",
        "define i32 @f() {\nentry:\n  %b = load i32, ptr @a, !range !5\n"
        "  ret i32 %b\n}\n!5 = !{i32 0, i32 1, i32 3, i32 4}",
        "define i32 @f() {\nentry:\n  %b = load i32, ptr @a, !range !5\n"
        "  ret i32 %b\n}\n!5 = !{i32 3, i32 3}",
        // Of an address, the same.
        "define ptr @f() {\nentry:\n  %b = load ptr, ptr @a, !align !5\n"
        "  ret ptr %b\n}",
        "define ptr @f() {\nentry:\n  %b = load ptr, ptr @a, !align !5\n"
        "  ret ptr %b\n}\n!5 = !{i64 0}",
        "define void @f() {\nentry:\n  store i32 0, ptr @a, !nonnull !5\n"
        "  ret void\n}\n!5 = !{}",
        "!5 = !{i32 x}", "!5 !{i32 1}", "!5 = ! i32 1",
        // Past the end, or before the start.
        "@b = global ptr getelementptr inbounds (i32, ptr @a, i64 2)",
        "@b = global ptr getelementptr inbounds (i32, ptr @a, i64 -1)",
        "define ptr @f() {\nentry:\n"
        "  ret ptr getelementptr inbounds (i32, ptr @a, i64 2)\n}",
        // Promises of an address without the one on its end.
        "define ptr @f(ptr %p, i64 %i) {\nentry:\n"
        "  %q = getelementptr nuw i8, ptr %p, i64 %i\n  ret ptr %q\n}",
        "@b = global ix 0", "@b = global i32 undef", "@b = local i32 0",
        "@b = global ptr getelementptr (i32, ptr @a, i64 undef)",
        "@b = global ptr getelementptr (i32, ptr @a)",
        "@b = global ptr getelementptr (i32, ptr null, i64 1)",
        "@b = global ptr getelementptr (%struct.a, ptr @a, i64 0, i32 2)",
        "@b = global ptr getelementptr (i32, ptr @a, i64 0, i32 0)",
        "@b = global ptr getelementptr (i32, ptr @a, i64 0",
        "@b = global [3 x i8] c\"a\\2\"", "@b = global [3 x i8] c\"a\\zz\"",
        "@b = global [2 x i8] c\"abc\"", "@b = global [2 x i8] c",
        "declare void @f(ptr align(", "define void @f() { ret void }",
        "define i32 @f() {\nentry:\n  ret i32 %b\n}",
        "define ptr @f() {\nentry:\n  ret ptr @b\n}",
        "define void @f() {\nentry:\n  call void @b()\n  ret void\n}",
        "define void @f() {\nentry:\n  br label %next\n}",
        "define void @f() {\nentry:\n  ret void, more\n}",
        "define void @f() {\nentry:\n  ret void more\n}"));

}  // namespace
}  // namespace bedrock
