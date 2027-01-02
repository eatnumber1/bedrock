// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What of two programs lies where, and what a specification says of them that
// cannot be.
//
// No proof was tried, for the reason in ir_test.cc: each reads a program.
#include "bedrock/equivalence/program.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "absl/base/attributes.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/equivalence/ir.h"
#include "bedrock/equivalence/spec.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::testing::ElementsAre;
using ::testing::Field;
using ::testing::HasSubstr;
using ::testing::IsNull;
using ::testing::NotNull;

// A Program and what it points to.
struct Made {
  Module before;
  Module now;
  Spec spec;
  std::optional<Program> program = std::nullopt;
};

absl::StatusOr<std::unique_ptr<Made>> Make(std::string_view before,
                                           std::string_view now,
                                           std::string_view spec) {
  auto made = std::make_unique<Made>();
  ASSIGN_OR_RETURN(made->before, ParseModule(before));
  ASSIGN_OR_RETURN(made->now, ParseModule(now));
  ASSIGN_OR_RETURN(made->spec, ParseSpec(spec));
  ASSIGN_OR_RETURN(made->program,
                   Program::Create(made->before, made->now, made->spec));
  return made;
}

// Make always gives one.
const Program &ProgramOf(const Made &made ABSL_ATTRIBUTE_LIFETIME_BOUND) {
  // NOLINTNEXTLINE(bugprone-unchecked-optional-access): the caller knows.
  return *made.program;
}

struct Wrong {
  std::string_view before;
  std::string_view now;
  std::string_view spec;
  std::string_view why;
};

class WrongProgramTest : public testing::TestWithParam<Wrong> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(WrongProgramTest, IsAnError) {
  auto [before, now, spec, why] = GetParam();
  absl::Status status = Make(before, now, spec).status();
  EXPECT_THAT(absl::StrCat(status), HasSubstr(why));
}

constexpr std::string_view kTwo = "%struct.a = type { i32, i32 }\n";
constexpr std::string_view kTwin =
    "%struct.a = type { i32, i32 }\n; twin \"struct.a\" \"struct.lost\"\n";
constexpr std::string_view kLinked =
    "source_filename = \"llvm-link\"\n%struct.a = type { i32, i32 }\n";
constexpr std::string_view kThree = "%struct.a = type { i32, i32, i32 }\n";

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    ProgramTest, WrongProgramTest,
    testing::Values(
        Wrong{kTwo, kTwo, "field struct.a 2", "no member 2 of struct.a"},
        Wrong{kTwo, kTwo, "field struct.b 0", "no member 0 of struct.b"},
        // Each would be taken for the other.
        Wrong{"", "@old = global i32 0\n@new = global i32 1\n",
              "renamed old new", "the new program has another old"},
        Wrong{"", "declare void @old()\ndeclare void @new()\n",
              "renamed old new", "the new program has another old"},
        Wrong{"", "@new = global i32 0\n@other = global i32 1\n",
              "renamed old new\nrenamed old other",
              "the new program has another old"},
        Wrong{kTwo, kTwo, "field struct.a 0 unless 1 5",
              "the guard of struct.a.0 has to be a field before it"},
        Wrong{kTwo, kTwo, "field struct.a 1 5:6\nfield struct.a 0 unless 1 5",
              "the guard of struct.a.0 has to be a field before it"},
        Wrong{kThree, kThree,
              "field struct.a 2\nfield struct.a 1 unless 2 5\n"
              "field struct.a 0 unless 1 5",
              "the guard of struct.a.0 has to be a field before it"},
        Wrong{kTwo, kThree, "field struct.a 2",
              "the old program has no struct.a.2"},
        Wrong{"", kTwo, "field struct.a 1",
              "the old program has no struct.a.1"},
        Wrong{kTwo, kThree, "", "struct.a has another number of members"},
        Wrong{kTwo, "%struct.a = type { i32, i64 }", "",
              "struct.a has another member 1"},
        Wrong{"%struct.a = type { i64 }", "%struct.a = type { ptr }", "",
              "struct.a has another member 0"},
        // Of two in the new version only one is said to be new.
        Wrong{kTwo, "%struct.a = type { i32, i32, i32, i32 }",
              "new_member struct.a 1",
              "struct.a has another number of members"},
        // One struct may have two names, in one of the versions or in both.
        Wrong{"%struct.a = type { i32, i32 }\n%struct.a.7 = type { i32, i32 }",
              kTwo, "field struct.a 0", "struct.a may be struct.a.7, too"},
        Wrong{"%struct.a.7 = type { i32, i32 }",
              "%struct.a.7 = type { i32, i32 }\n%struct.a = type { i32, i32 }",
              "field struct.a.7 0", "struct.a.7 may be struct.a, too"},
        Wrong{kTwo, "%struct.a = type { i32, i32 }\n%struct.a.base = type {}",
              "field struct.a 0", "struct.a may be struct.a.base, too"},
        Wrong{kTwo,
              "%struct.a = type { i32, i32 }\n%struct.a.base.3 = type { i8 }",
              "field struct.a 0", "struct.a may be struct.a.base.3, too"},
        Wrong{kTwo,
              "%struct.a = type { i32, i64 }\n%struct.a.base = type { i32 }",
              "field struct.a.base 0", "struct.a.base may be struct.a, too"},
        // What is said of one would be said of the other, which the linked
        // program has by the same name.
        Wrong{kTwin, kTwo, "field struct.a 0 5:6",
              "struct.a may be struct.lost, too"},
        Wrong{kTwo, kTwin, "field struct.a 1\nfield struct.a 0 unless 1 5",
              "struct.a may be struct.lost, too"},
        Wrong{kTwin, kTwin, "field struct.a 0 range 0 1",
              "struct.a may be struct.lost, too"},
        Wrong{kTwin, kTwin, "field struct.a 0 extent 8",
              "struct.a may be struct.lost, too"},
        Wrong{kTwin, kTwin, "field struct.a 0\ndiffers f struct.a 0",
              "struct.a may be struct.lost, too"},
        Wrong{kTwin, kTwin, "allocator struct.a 0 0",
              "struct.a may be struct.lost, too"},
        Wrong{kTwin, kTwin, "releaser struct.a 0",
              "struct.a may be struct.lost, too"},
        // A linked program in which nobody looked for the names.
        Wrong{kTwo, kLinked, "field struct.a 0 5:6",
              "struct.a may be another, too"},
        Wrong{kLinked, kTwo, "field struct.a 0 5:6",
              "struct.a may be another, too"}));

// Names that are alike and mean two structs.
TEST(ProgramTest, AFieldMayBeOfAStructThatSharesAName) {
  constexpr std::string_view kText =
      "%struct.a = type { i32, i32 }\n%struct.a.1 = type { i32, i64 }\n"
      "%struct.a.2 = type { i32 }\n%struct.ab = type { i32, i32 }\n"
      "%struct.b.1 = type { i32, i32 }\n%struct.a.b = type { i32, i32 }\n"
      "%struct.a7 = type { i32, i32 }\n%struct.a8 = type { i32, i32 }\n"
      "%7 = type { i32, i32 }\n";
  ASSERT_OK_AND_ASSIGN(
      auto made, Make(kText, kText, "field struct.a 1\nfield struct.a7 1"));
  EXPECT_THAT(ProgramOf(*made).fields(),
              ElementsAre(Field(&FieldMemory::name, "struct.a.1"),
                          Field(&FieldMemory::name, "struct.a7.1")));
}

// The uses of the other are then uses of a member that is kept apart, too.
TEST(ProgramTest, AMemberIsKeptApartInTwoStructsWithOneName) {
  for (std::string_view text : {kTwin, kLinked}) {
    ASSERT_OK_AND_ASSIGN(auto made, Make(text, text, "field struct.a 1"));
    EXPECT_THAT(ProgramOf(*made).fields(),
                ElementsAre(Field(&FieldMemory::name, "struct.a.1")));
  }
}

TEST(ProgramTest, AMemberThatMovedHasAMemoryOfItsOwn) {
  ASSERT_OK_AND_ASSIGN(
      auto made,
      Make("%struct.a = type { i32, i32, i32 }\n%struct.gone = type { i8 }\n"
           "%struct.lost = type { i8, i8 }\n",
           "%struct.a = type { i32, i32, i32, i32 }\n"
           "%struct.new = type { i8, i32 }\n"
           "@g = global { i64, i32 } zeroinitializer\n",
           "field struct.a 2\nnew_member struct.a 1\n"
           "new_member struct.lost 1\n"
           "new_member struct.new 0\nnew_member struct.none 0"));
  const Program &program = ProgramOf(*made);
  // The named one, the new one, and the last, which moved.
  EXPECT_THAT(program.fields(),
              ElementsAre(Field(&FieldMemory::name, "struct.a.2"),
                          Field(&FieldMemory::name, "struct.a.1"),
                          Field(&FieldMemory::name, "struct.a.3")));
  EXPECT_EQ(program.fields()[2].offset, 8);
  EXPECT_EQ(program.OldSize(kNow, 16), 12);
  EXPECT_EQ(program.OldSize(kNow, 5), 5);
  EXPECT_EQ(program.OldSize(kBefore, 16), 16);
  TypeRef only_new = made->now.structs.at("struct.new");
  EXPECT_EQ(program.Offset(kNow, only_new, 1), 4);
  EXPECT_EQ(program.Offset(kNow, Known(made->now.globals.at("g").type), 1), 8);
}

TEST(ProgramTest, FindsAStructWhereverALargerOneHasIt) {
  constexpr std::string_view kText =
      "%struct.a = type { i32, i32 }\n"
      "%struct.array = type { i32, [3 x %struct.a] }\n"
      "%struct.deep = type { [2 x [2 x %struct.a]], [5 x i8], i64 }\n"
      "%struct.other = type { i64, i64, i64, i64, i64 }\n";
  ASSERT_OK_AND_ASSIGN(auto made, Make(kText, kText, "field struct.a 1"));
  using Span = Program::Span;
  auto spans = [&](uint64_t size) {
    return ProgramOf(*made).SpansOf(kNow, 0, size);
  };
  EXPECT_THAT(spans(8), ElementsAre(Span{.offset = 0}));
  EXPECT_THAT(spans(28), ElementsAre(Span{.offset = 4, .size = 24}));
  EXPECT_THAT(spans(48), ElementsAre(Span{.offset = 0, .size = 16},
                                     Span{.offset = 16, .size = 16}));
  EXPECT_THAT(spans(40), ElementsAre());
}

TEST(ProgramTest, AGlobalHasOneAddressOnlyIfItIsTheSame) {
  ASSERT_OK_AND_ASSIGN(
      auto made,
      Make("@same = global i32 1\n@bytes = global i32 1\n"
           "@constant = global i32 1\n@defined = global i32 0\n"
           "@unnamed.1 = unnamed_addr constant i32 7\n@old = global i32 3\n"
           "@elsewhere = external constant i32\n"
           "@unset = constant { i8, i32 } { i8 1, i32 undef }\n"
           "@set = constant { i8, i32 } { i8 1, i32 undef }\n",
           "@same = global i32 1\n@bytes = global i32 2\n"
           "@constant = constant i32 1\n@defined = external global i32\n"
           "@unnamed.2 = unnamed_addr constant i32 7\n@new = global i32 3\n"
           "@elsewhere = external constant i32\n"
           "@unset = constant { i8, i32 } { i8 1, i32 undef }\n"
           "@set = constant { i8, i32 } { i8 1, i32 0 }\n",
           "renamed old new"));
  auto is_same = [&](std::string_view old_name, std::string_view new_name) {
    return ProgramOf(*made).FindGlobal(kBefore, old_name)->address ==
           ProgramOf(*made).FindGlobal(kNow, new_name)->address;
  };
  EXPECT_TRUE(is_same("same", "same"));
  EXPECT_TRUE(is_same("unset", "unset"));
  EXPECT_FALSE(is_same("set", "set"));
  EXPECT_FALSE(is_same("bytes", "bytes"));
  EXPECT_FALSE(is_same("constant", "constant"));
  EXPECT_FALSE(is_same("defined", "defined"));
  EXPECT_TRUE(is_same("unnamed.1", "unnamed.2"));
  EXPECT_TRUE(is_same("old", "new"));
  EXPECT_TRUE(is_same("elsewhere", "elsewhere"));
  // What it is nobody knows.
  EXPECT_FALSE(
      ProgramOf(*made).FindGlobal(kNow, "elsewhere")->table.has_value());
  EXPECT_THAT(ProgramOf(*made).FindGlobal(kNow, "old"), IsNull());
}

TEST(ProgramTest, AFunctionIsFoundByItsOldName) {
  constexpr std::string_view kText =
      "define void @old() {\nentry:\n  ret void\n}\n"
      "define void @kept() {\nentry:\n  ret void\n}\n";
  ASSERT_OK_AND_ASSIGN(auto made,
                       Make(kText,
                            "define void @new() {\nentry:\n  ret void\n}\n"
                            "define void @kept() {\nentry:\n  ret void\n}\n",
                            "renamed old new\nrenamed kept none\n"
                            "inline kept in new old\ninline old"));
  const Program &program = ProgramOf(*made);
  ASSERT_THAT(program.FindFunction(kNow, "old"), NotNull());
  EXPECT_EQ(program.FindFunction(kNow, "old")->name, "new");
  EXPECT_THAT(program.FindFunction(kNow, "kept"), NotNull());
  EXPECT_THAT(program.FindFunction(kNow, "new"), IsNull());
  EXPECT_THAT(program.FindFunction(kBefore, "new"), IsNull());
  EXPECT_TRUE(program.IsInlined("kept", "old"));
  EXPECT_FALSE(program.IsInlined("kept", "kept"));
  EXPECT_TRUE(program.IsInlined("old", "kept"));
  EXPECT_FALSE(program.IsInlined("none", "kept"));
}

TEST(ProgramTest, TwoMayChangeTheirNames) {
  constexpr std::string_view kText =
      "define void @a() {\nentry:\n  ret void\n}\n"
      "define void @b() {\nentry:\n  ret void\n}\n";
  ASSERT_OK_AND_ASSIGN(auto made,
                       Make(kText, kText, "renamed a b\nrenamed b a"));
  EXPECT_EQ(Known(ProgramOf(*made).FindFunction(kNow, "a"))->name, "b");
  EXPECT_EQ(Known(ProgramOf(*made).FindFunction(kNow, "b"))->name, "a");
}

TEST(ProgramTest, WhatAFunctionUsesIsWhatThoseItCallsUse) {
  constexpr std::string_view kText = R"(
%struct.a = type { i32, i32 }
declare void @outside()
declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, i1)
declare token @llvm.coro.id(i32, ptr, ptr, ptr)
declare void @llvm.va_start.p0(ptr)
declare void @llvm.unheard.of(ptr)
define void @has_more(...) {
entry:
  %list = alloca [3 x i64]
  call void @llvm.va_start.p0(ptr %list)
  ret void
}
define void @asks() {
entry:
  %given = alloca i32
  call void @llvm.unheard.of(ptr %given)
  ret void
}
define void @waits() {
entry:
  %promise = alloca i32
  %own = alloca i32
  call void @llvm.memcpy.p0.p0.i64(ptr %own, ptr %promise, i64 4, i1 false)
  %id = call token @llvm.coro.id(i32 16, ptr %promise, ptr null, ptr null)
  ret void
}
define void @calls() {
entry:
  call void @outside()
  ret void
}
@variable = global i32 0
define void @calls_a_variable() {
entry:
  call void @variable()
  ret void
}
define void @calls_a_pointer(ptr %writes) {
entry:
  call void %writes()
  ret void
}
define void @a_first() {
entry:
  call void @calls()
  call void @calls()
  ret void
}
define void @copies(ptr %to, ptr %from, i64 %size) {
entry:
  call void @llvm.memcpy.p0.p0.i64(ptr %to, ptr %from, i64 8, i1 false)
  call void @llvm.memcpy.p0.p0.i64(ptr %to, ptr %from, i64 %size, i1 false)
  ret void
}
define i32 @reads(ptr %a) {
entry:
  %second = getelementptr %struct.a, ptr %a, i64 0, i32 1
  %value = load i32, ptr %second
  ret i32 %value
}
define void @writes(ptr %a, i32 %value) {
entry:
  %second = getelementptr %struct.a, ptr %a, i64 0, i32 1
  store i32 %value, ptr %second
  ret void
}
define void @keeps(ptr %a, ptr %to) {
entry:
  %second = getelementptr %struct.a, ptr %a, i64 0, i32 1
  store ptr %second, ptr %to
  ret void
}
)";
  ASSERT_OK_AND_ASSIGN(auto made, Make(kText, kText, "field struct.a 1"));
  const Program &program = ProgramOf(*made);
  EXPECT_THAT(program.FindAccess(kNow, "outside"), IsNull());
  EXPECT_THAT(program.FindAccess(kNow, "none"), IsNull());
  auto uses = [&](std::string_view name) {
    const Access &access = *program.FindAccess(kNow, name);
    return std::pair(!access.reads.empty(), !access.writes.empty());
  };
  EXPECT_TRUE(program.FindAccess(kNow, "a_first")->goes_outside);
  EXPECT_FALSE(program.FindAccess(kNow, "copies")->goes_outside);
  // Where a coroutine waits, others run, and have what it gave LLVM.
  EXPECT_TRUE(program.FindAccess(kNow, "waits")->goes_outside);
  EXPECT_THAT(program.Escaping(*Known(program.FindFunction(kNow, "waits"))),
              ElementsAre("promise"));
  // machine.h calls these as it does a function outside, or not at all.
  EXPECT_THAT(program.Escaping(*Known(program.FindFunction(kNow, "has_more"))),
              ElementsAre("list"));
  EXPECT_THAT(program.Escaping(*Known(program.FindFunction(kNow, "asks"))),
              ElementsAre("given"));
  EXPECT_TRUE(program.FindAccess(kNow, "calls_a_variable")->goes_outside);
  EXPECT_TRUE(program.FindAccess(kNow, "calls_a_pointer")->goes_outside);
  EXPECT_EQ(uses("calls_a_pointer"), std::pair(false, false));
  EXPECT_EQ(uses("copies"), std::pair(true, true));
  EXPECT_EQ(uses("reads"), std::pair(true, false));
  EXPECT_EQ(uses("writes"), std::pair(false, true));
  // Where its address goes, it may be read and written.
  EXPECT_EQ(uses("keeps"), std::pair(true, true));
}

}  // namespace
}  // namespace bedrock
