// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What the reader of LLVM's text does with what it does not know. What it does
// know, equivalence_test.cc reads.
//
// No proof: one was tried (2026-12-28), that a line with one global is read,
// whatever its letter. crux-llvm stops where the name is put into
// absl::btree_map, which takes pointers for numbers.
#include "bedrock/equivalence/ir.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/substitute.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "re2/re2.h"

namespace bedrock {
namespace {

using ::absl_testing::StatusIs;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::Key;
using ::testing::Pair;

std::string WithBody(std::string_view body) {
  return absl::StrCat("define i32 @f(i32 %a, ptr %p) {\nentry:\n  ", body,
                      "\n}\n");
}

TEST(ParseModuleTest, KeepsWhatMakesAResultUndefined) {
  ASSERT_OK_AND_ASSIGN(Module module,
                       ParseModule(WithBody("%b = add nsw i32 %a, 1\n"
                                            "  %c = call range(i32 0, 5) i32 "
                                            "@f(i32 %a, ptr %p)\n"
                                            "  ret i32 %b")));
  const Instruction &add = module.functions.at("f").blocks[0].instructions[0];
  EXPECT_EQ(add.word, "add");
  EXPECT_TRUE(add.no_signed_wrap);
  EXPECT_FALSE(add.no_unsigned_wrap);
  EXPECT_THAT(module.functions.at("f").blocks[0].instructions[1].promises,
              ElementsAre("range(i320,5)"));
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
        "%b = add i256 0, 1", "%b = icmp samesign ult i32 %a, 1",
        "%b = load i32, ptr %p, !invariant.load !5",
        "%b = load i32, ptr %p, align x", "%b = call i32 @f(i32 %a), !range !5",
        "%b = fcmp bad float 1.0, 2.0", "%b = fadd float 1.0, x, !dbg !5",
        "%b = fadd float f0xg, 2.0", "%b = fadd float 0xg, 2.0",
        "%b = fadd half 1.0, 2.0", "%b = add i128 x, 1",
        "%b = fadd x86_fp80 +inf, 2.0",
        "%b = fadd x86_fp80 f0x3FFF8000000000000000, 2.0",
        "%b = add i64 18446744073709551616, 1",
        "%b = atomicrmw nand ptr %p, i32 1 seq_cst",
        "%b = atomicrmw add ptr %p, i32 1, !dbg !5", "fence, !dbg !5",
        "%b = cmpxchg ptr %p, i32 1, i32 2 seq_cst, !dbg !5",
        "%b = load atomic i32, ptr %p, align 4", "%b = extractvalue i32 %a, 0",
        "%b = extractvalue { i32 } undef, 1, !dbg !5",
        "%b = extractvalue { i32 } { i32 x }, 0",
        "%b = extractvalue { { i32 } } { { i32 } { i32 1 } }, 0",
        "%b = extractvalue { { i32 } } zeroinitializer, 0",
        "%b = insertvalue { i32 } undef, i32 1, x, !dbg !5",
        "%b = extractelement i32 %a, i32 0, !dbg !5",
        "%b = add <0 x i32> undef, undef", "%b = add <2 x ix> undef, undef",
        "%b = add i32 1+2, 1",
        "%b = extractvalue { i32 } splat (i32 1), 0, !dbg !5",
        "%b = shufflevector <2 x i32> undef, <2 x i32> undef, i32 1, !dbg !5",
        "%b = add <x x i32> undef, undef", "%b = add <2 x {}> undef, undef",
        "%b = add <2 x i32> [i32 1, i32 1], undef",
        "%b = add <2 x i32> <i32 1>, undef",
        "%b = add <2 x i32> splat (i32 x), undef",
        "%b = add <2 x ptr> <ptr @f, ptr @f>, undef",
        "%b = shufflevector i32 1, i32 1, i32 1, !dbg !5",
        "%b = shufflevector <2 x i32> undef, <2 x i32> undef, <1 x i32> <i32 "
        "4>, !dbg !5",
        "%b = shufflevector <2 x i32> undef, <2 x i32> undef, <1 x i32> undef, "
        "!dbg !5",
        "%b = add i32 ptrtoint (ptr @f to i32), 1",
        "store { ptr, i32 } { ptr @f, i32 1 }, ptr %p",
        "%b = extractvalue { ptr } { ptr @f }, 0",
        "%b = add i64 sub (i64 5, i64 1), 1",
        "%b = add i64 sub (ix 5, i64 1), 1",
        "%b = add i64 sub (i64 ptrtoint (ptr @f to i64), ix 1), 1",
        "%b = add i64 sub (i64 ptrtoint (ptr @f to i64), i64 ptrtoint (ptr @f "
        "to i64)), 1",
        "call void @llvm.assume(i1 true) [ \"align\"(ptr %p, x 8) ]"));

// Each kind of value, and what became of it.
TEST(ParseModuleTest, ReadsNumbersOfEachKind) {
  auto first = [](std::string_view body) -> absl::StatusOr<Value> {
    ASSIGN_OR_RETURN(Module module, ParseModule(WithBody(body)));
    return module.functions.at("f").blocks[0].instructions[0].operands[0];
  };
  struct Number {
    std::string_view body = {};
    uint64_t low = 0;
    uint64_t high = 0;
  };
  // source: IEEE 754: 1.5 is 0x3fc00000, and as a double 0x3ff8000000000000.
  for (const Number &number :
       {Number{.body = "%b = fadd float 1.500000e+00, 0.0", .low = 0x3fc00000},
        Number{.body = "%b = fadd double 1.500000e+00, 0.0",
               .low = 0x3ff8000000000000},
        Number{.body = "%b = fadd float 0x3FF8000000000000, 0.0",
               .low = 0x3fc00000},
        Number{.body = "%b = fadd double 0x3FF8000000000000, 0.0",
               .low = 0x3ff8000000000000},
        Number{.body = "%b = fadd float f0x3FC00000, 0.0", .low = 0x3fc00000},
        Number{.body = "%b = fadd double +inf, 0.0", .low = 0x7ff0000000000000},
        // source: Intel's manual, volume 1, 4.2.2: 1 is the first bit of the
        // fraction, with 16383 above it, and the sign above that.
        Number{.body = "%b = fadd x86_fp80 -1.500000e+00, 0.0",
               .low = 0xc000000000000000,
               .high = 0xbfff},
        Number{.body = "%b = fadd x86_fp80 4.000000e+00, 0.0",
               .low = 0x8000000000000000,
               .high = 0x4001},
        Number{.body = "%b = fadd x86_fp80 -0.0, 0.0", .high = 0x8000},
        Number{.body = "%b = add i128 18446744073709551617, 0",
               .low = 1,
               .high = 1},
        Number{.body = "%b = add i128 -2, 0",
               .low = ~uint64_t{1},
               .high = ~uint64_t{0}},
        Number{.body = "%b = add i65 -2, 0", .low = ~uint64_t{1}, .high = 1}}) {
    ASSERT_OK_AND_ASSIGN(Value value, first(number.body));
    EXPECT_EQ(value.number, number.low) << number.body;
    EXPECT_EQ(value.high, number.high) << number.body;
  }
  ASSERT_OK_AND_ASSIGN(Value all, first("%b = add <3 x i8> splat (i8 7), "
                                        "zeroinitializer"));
  EXPECT_EQ(all.elements.size(), 3);
  EXPECT_EQ(all.elements[2].number, 7);
  ASSERT_OK_AND_ASSIGN(
      Value pair, first("%b = extractvalue { i8, i32 } { i8 1, i32 2 }, 1"));
  EXPECT_EQ(pair.elements[1].number, 2);
  ASSERT_OK_AND_ASSIGN(Value place,
                       first("%b = add i64 ptrtoint (ptr @f to i64), 0"));
  EXPECT_EQ(place.name, "f");
  ASSERT_OK_AND_ASSIGN(
      Value before,
      first("%b = add i64 sub (i64 ptrtoint (ptr @f to i64), i64 1), 0"));
  EXPECT_EQ(before.name, "f");
  EXPECT_EQ(before.number, ~uint64_t{0});
}

// As clang writes it, for a member that is not virtual. If the other way may be
// gone, nothing says what is called.
TEST(ParseModuleTest, ACallByAPointerToAMemberIsOneOfIt) {
  auto callee = [](std::string_view is_virtual,
                   std::string_view end) -> absl::StatusOr<Value> {
    ASSIGN_OR_RETURN(Module module,
                     ParseModule(absl::Substitute(R"(
declare void @m(ptr)
define void @f(ptr %this, i1 %c) {
entry:
  br i1 $0, label %virtual, label %nonvirtual
virtual:
  %vtable = load ptr, ptr %this, align 8
  %at = getelementptr i8, ptr %vtable, i64 sub (i64 ptrtoint (ptr @m to i64), i64 1), !nosanitize !5
  %virtualfn = load ptr, ptr %at, align 8, !nosanitize !5
  br label %end
nonvirtual:
  br label %end
end:
  %callee = phi ptr [ %virtualfn, %virtual ], [ @m, %nonvirtual ]
  call void %callee(ptr %this)
  $1
}
)",
                                                  is_virtual, end)));
    return module.functions.at("f").blocks.back().instructions[1].callee;
  };
  ASSERT_OK_AND_ASSIGN(Value called, callee("false", "ret void"));
  EXPECT_EQ(called.kind, Value::Kind::kGlobal);
  EXPECT_EQ(called.name, "m");
  using Case = std::pair<std::string_view, std::string_view>;
  for (auto [is_virtual, end] :
       {Case("%c", "ret void"), Case("true", "ret void"),
        Case("false", "br label %virtual")}) {
    ASSERT_OK_AND_ASSIGN(called, callee(is_virtual, end));
    EXPECT_EQ(called.kind, Value::Kind::kRegister) << is_virtual << end;
  }

  // Of two ways to `end`, where one is from a block that nothing goes to.
  auto at_end = [](std::string_view gone,
                   std::string_view place) -> absl::StatusOr<Value> {
    ASSIGN_OR_RETURN(Module module, ParseModule(absl::Substitute(R"(
declare void @m(ptr)
define void @f(ptr %g) {
entry:
  br label %end
gone:
  $0
end:
  %other = phi i64 [ 0, %gone ], [ 1, %entry ]
  %callee = phi ptr [ %g, %gone ], [ $1, %entry ]
  call void %callee(ptr null)
  ret void
}
)",
                                                                 gone, place)));
    return module.functions.at("f").blocks.back().instructions[2].callee;
  };
  ASSERT_OK_AND_ASSIGN(called, at_end("br label %end", "@m"));
  EXPECT_EQ(called.name, "m");
  // It is not said where a block without an end goes.
  for (auto [gone, place] :
       {Case("", "@m"),
        Case("br label %end", "getelementptr (i8, ptr @m, i64 8)")}) {
    ASSERT_OK_AND_ASSIGN(called, at_end(gone, place));
    EXPECT_EQ(called.kind, Value::Kind::kRegister) << gone << place;
  }
}

TEST(ParseModuleTest, ReadsWhatVariablesHave) {
  ASSERT_OK_AND_ASSIGN(
      Module module,
      ParseModule(
          "@one = global i32 1\n"
          "@same = alias i32, ptr @one\n"
          "@again = internal alias void (ptr), ptr @same\n"
          "@to = global ptr @again\n"
          "@some = constant { i8, i32 } { i8 1, i32 undef }\n"
          "@poisoned = global i32 poison\n"
          "@floats = global { i8, <2 x float>, float } zeroinitializer\n"
          "@table = global { [3 x ptr] } zeroinitializer\n"
          "@virtual = global ptr getelementptr inbounds inrange(-16, 8) "
          "({ [3 x ptr] }, ptr @table, i32 0, i32 0, i32 2)\n"
          "@many = global <2 x i16> <i16 1, i16 2>\n"
          "@wide = global i128 18446744073709551617\n"
          "@slash = constant [2 x i8] c\"\\\\a\"\n"
          "@mine = thread_local global i32 0\n"
          "@away = extern_weak global i32\n"
          "define void @first() section \"start\" {\nentry:\n"
          "  call void @other(ptr @same)\n  ret void\n}\n"
          "define void @other(ptr byval(i32) %p) {\nentry:\n"
          "  call void asm sideeffect \"nop\", \"\"()\n"
          "  ret void\n}\n"
          "@llvm.global_ctors = appending global [1 x { i32, ptr, ptr "
          "}] [{ i32, ptr, ptr } { i32 258, ptr @first, ptr null }]"));
  EXPECT_EQ(module.globals.at("to").addresses.at(0).name, "one");
  const Instruction &call =
      module.functions.at("first").blocks[0].instructions[0];
  EXPECT_EQ(call.operands[0].name, "one");
  EXPECT_THAT(module.globals.at("some").undefined, ElementsAre(Pair(4, 4)));
  EXPECT_THAT(module.globals.at("poisoned").undefined, ElementsAre(Pair(0, 4)));
  // A byte, seven for the alignment, two numbers and one, and the end.
  EXPECT_EQ(module.globals.at("floats").bytes.size(), 24);
  EXPECT_EQ(module.globals.at("virtual").addresses.at(0).number, 16);
  EXPECT_THAT(module.globals.at("many").bytes, ElementsAre(1, 0, 2, 0));
  EXPECT_EQ(module.globals.at("wide").bytes[8], 1);
  EXPECT_THAT(module.globals.at("slash").bytes, ElementsAre('\\', 'a'));
  EXPECT_FALSE(module.globals.at("away").is_defined);
  EXPECT_THAT(
      module.functions.at("other").blocks[0].instructions[0].callee.name,
      HasSubstr("nop"));
  ASSERT_EQ(module.constructors.size(), 1);
  EXPECT_EQ(module.constructors[0].function, "first");
  EXPECT_EQ(module.constructors[0].priority, 258);
  // By another name.
  ASSERT_OK_AND_ASSIGN(
      Module other,
      ParseModule("@other = alias void (), ptr @first\n"
                  "define void @first() {\nentry:\n  ret void\n}\n"
                  "@llvm.global_ctors = appending global [1 x { i32, ptr, ptr "
                  "}] [{ i32, ptr, ptr } { i32 1, ptr @other, ptr null }]"));
  EXPECT_EQ(other.constructors[0].function, "first");
}

// What clang makes of the kernel's C, and of no other program of ours.
constexpr std::string_view kKernel = R"(
module asm(target_features: "+cx8", target_cpu: "x86-64")
    ".globl made ; made: ret ; .quad kept"
    "\09.set other, kept"
declare void @made()
@other = external global i32
declare void @mad()
declare i64 @llvm.read_register.i64(metadata)
declare void @llvm.write_register.i64(metadata, i64)
define void @kept() align 16 prefalign(16) {
entry:
  %x = alloca i32, align 4
  store i32 0, ptr %x, align 4, !annotation !1
  ret void
}
define i1 @static_branch(ptr %key) {
entry:
  callbr void asm sideeffect "jmp ${1:l}", "i,!i"(ptr %key) #2
          to label %no [label %yes], !srcloc !1

no:
  ret i1 false

yes:
  ret i1 true
}
define i64 @stack() {
entry:
  %a = call i64 @llvm.read_register.i64(metadata !0)
  ret i64 %a
}
define void @calls_on_the_stack() {
entry:
  %a = call i64 @llvm.read_register.i64(metadata !0)
  %b = call i64 asm sideeffect "call f", "={rsp},{rsp},~{flags}"(i64 %a) #2, !srcloc !1
  call void @llvm.write_register.i64(metadata !0, i64 %b)
  ret void
}
define void @calls() {
entry:
  call void @made()
  ret void
}
define i32 @reads() {
entry:
  %a = load i32, ptr @other
  ret i32 %a
}
define void @calls_mad() {
entry:
  call void @mad()
  call void @kept()
  ret void
}
!0 = !{!"rsp"}
!1 = !{!"auto-init"}
)";

TEST(ParseModuleTest, ReadsWhatOnlyAKernelHas) {
  std::vector<std::string> entries = {"static_branch", "stack",
                                      "calls_on_the_stack", "calls_mad"};
  ASSERT_OK_AND_ASSIGN(Module module, ParseModule(kKernel, entries));
  EXPECT_EQ(module.assembly,
            ".globl made ; made: ret ; .quad kept\n\t.set other, kept\n");
  // The assembly, which way it goes, and the two ways.
  const std::vector<Instruction> &way =
      module.functions.at("static_branch").blocks[0].instructions;
  ASSERT_EQ(way.size(), 3);
  EXPECT_THAT(way[0].callee.name, HasSubstr("jmp"));
  EXPECT_EQ(way[0].type->kind, Type::Kind::kVoid);
  EXPECT_THAT(way[1].callee.name, HasSubstr("jmp"));
  EXPECT_NE(way[1].callee.name, way[0].callee.name);
  EXPECT_EQ(way[1].operands.size(), 1);
  EXPECT_EQ(way[2].code, Code::kSwitch);
  EXPECT_EQ(way[2].operands[0].name, way[1].result);
  EXPECT_THAT(way[2].labels, ElementsAre("no", "yes"));
  const Instruction &read =
      module.functions.at("stack").blocks[0].instructions[0];
  EXPECT_EQ(read.callee.kind, Value::Kind::kAssembly);
  EXPECT_THAT(read.callee.name, HasSubstr("rsp"));
  EXPECT_THAT(read.operands, IsEmpty());
  // The register has what is written to it, so nothing is left of the write.
  const std::vector<Instruction> &call =
      module.functions.at("calls_on_the_stack").blocks[0].instructions;
  ASSERT_EQ(call.size(), 3);
  EXPECT_THAT(call[1].callee.name, HasSubstr("call f"));
  EXPECT_EQ(call[2].code, Code::kReturn);
}

// A write to a register that may change what it has.
struct Write {
  std::string_view name;
  std::string_view body;
  std::string_view metadata = "!0 = !{!\"rsp\"}\n";
};

class WrongWriteTest : public testing::TestWithParam<Write> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(WrongWriteTest, IsRefused) {
  EXPECT_THAT(ParseModule(absl::StrCat("define void @f(i64 %x) {\nentry:\n",
                                       GetParam().body, "  ret void\n}\n",
                                       GetParam().metadata)),
              StatusIs(absl::StatusCode::kUnimplemented,
                       HasSubstr("a write to a register")))
      << GetParam().name;
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    All, WrongWriteTest,
    testing::Values(
        Write{"First",
              "  call void @llvm.write_register.i64(metadata !0, i64 %x)\n"},
        Write{"OfAnother",
              "  %a = call i64 asm \"\", \"={rsp}\"()\n"
              "  call void @llvm.write_register.i64(metadata !0, i64 %x)\n"},
        Write{"OfANumber",
              "  %a = call i64 asm \"\", \"={rsp}\"()\n"
              "  call void @llvm.write_register.i64(metadata !0, i64 1)\n"},
        Write{"OfNoAssembly",
              "  %a = add i64 %x, 1\n"
              "  call void @llvm.write_register.i64(metadata !0, i64 %a)\n"},
        Write{"AfterMore",
              "  %a = call i64 asm \"\", \"={rsp}\"()\n"
              "  call void asm \"pop %rax\", \"\"()\n"
              "  call void @llvm.write_register.i64(metadata !0, i64 %a)\n"},
        Write{"OfAnyRegister",
              "  %a = call i64 asm \"\", \"=r\"()\n"
              "  call void @llvm.write_register.i64(metadata !0, i64 %a)\n"},
        Write{"OfOneOfTwoRegisters",
              "  %a = call i64 asm \"\", \"={rsp}|={rax}\"()\n"
              "  call void @llvm.write_register.i64(metadata !0, i64 %a)\n"},
        // It changes nothing either, but no compiler writes it.
        Write{"OfWhatWasRead",
              "  %a = call i64 @llvm.read_register.i64(metadata !0)\n"
              "  call void @llvm.write_register.i64(metadata !0, i64 %a)\n"},
        // Its text is no constraint.
        Write{"OfATextThatSaysSo",
              "  %a = call i64 asm \"={rsp},\", \"=r\"()\n"
              "  call void @llvm.write_register.i64(metadata !0, i64 %a)\n"},
        Write{"OfHalf",
              "  %a = call i32 asm \"\", \"={rsp}\"()\n"
              "  call void @llvm.write_register.i32(metadata !0, i32 %a)\n"},
        Write{"ToAnother",
              "  %a = call i64 asm \"\", \"={rsp}\"()\n"
              "  call void @llvm.write_register.i64(metadata !0, i64 %a)\n",
              "!0 = !{!\"rbp\"}\n"},
        Write{"ToUnknown",
              "  %a = call i64 asm \"\", \"={rsp}\"()\n"
              "  call void @llvm.write_register.i64(metadata !0, i64 %a)\n",
              ""}));

// What the assembly of a file defines is not read, so a proof that comes to it
// would not know what it does. A name that it only has in another is none.
TEST(ParseModuleTest, KnowsNotWhatAssemblyMayDefine) {
  for (std::string entry : {"calls", "reads"}) {
    std::vector<std::string> entries = {entry};
    EXPECT_THAT(ParseModule(kKernel, entries),
                StatusIs(absl::StatusCode::kUnimplemented,
                         HasSubstr("the assembly of the program")))
        << entry;
  }
  EXPECT_THAT(ParseModule(kKernel),
              StatusIs(absl::StatusCode::kUnimplemented, HasSubstr("made")));
  std::vector<std::string> calls = {"calls"};
  ASSERT_OK_AND_ASSIGN(Module known, ParseWhatIsKnown(kKernel, calls));
  EXPECT_TRUE(known.unread.contains("made"));
  // Of what is trusted nobody asks for the body.
  std::vector<std::string> made = {"made"};
  ASSERT_OK_AND_ASSIGN(known, ParseWhatIsKnown(kKernel, calls, made));
  EXPECT_THAT(known.unread, IsEmpty());
  // Nor does who says what it takes for granted of each that has none.
  ASSERT_OK_AND_ASSIGN(known, ParseProgram(kKernel));
  EXPECT_THAT(known.unread, IsEmpty());
  EXPECT_THAT(known.functions.at("made").blocks, IsEmpty());
  EXPECT_FALSE(known.globals.at("other").is_defined);
  EXPECT_FALSE(known.functions.at("calls").blocks.empty());
}

constexpr std::string_view kMuch = R"(
%struct.x = type { fp128 }
%struct.y = type { %struct.x }
%struct.used = type { i32 }
%struct.opaque = type opaque
@counted = global i32 0
@other = global i32 0
@odd = global fp128 0.0
@llvm.global_ctors = appending global [3 x { i32, ptr, ptr }] [{ i32, ptr, ptr } { i32 1, ptr @counts, ptr null }, { i32, ptr, ptr } { i32 2, ptr @apart, ptr null }, { i32, ptr, ptr } { i32 3, ptr @through, ptr null }]
define void @counts() {
entry:
  store i32 1, ptr @counted
  store i32 1, ptr @other
  ret void
}
define void @through() {
entry:
  store i32 2, ptr @other
  ret void
}
define void @apart() {
entry:
  ret void
}
define i32 @f() {
entry:
  %x = load %struct.used, ptr @counted
  %a = load i32, ptr @counted
  ret i32 %a
}
define i32 @calls() {
entry:
  %a = call i32 @unknown()
  %b = load i32, ptr @counted, !range !9
  ret i32 %a
}
define i32 @of_missing() {
entry:
  %a = call i32 @missing()
  ret i32 %a
}
define i32 @of_opaque() {
entry:
  %a = getelementptr %struct.opaque, ptr @counted, i64 0
  ret i32 1
}
define i32 @unknown() {
entry:
  %a = load i32, ptr @counted, !range !9
  %b = what is this
  ret i32 %none
}
define i32 @of_odd() {
entry:
  %a = load i32, ptr @odd
  ret i32 %a
}
define i32 @of_type() {
entry:
  %a = getelementptr %struct.y, ptr @counted, i64 0
  ret i32 1
}
)";

TEST(ParseModuleTest, WhatIsNotNeededMayBeUnknown) {
  EXPECT_FALSE(ParseModule(kMuch).ok());
  ASSERT_OK_AND_ASSIGN(Module module,
                       ParseModule(kMuch, std::array<std::string, 1>{"f"}));
  // What runs before is there for a variable that is needed, or for one that
  // another of those uses.
  EXPECT_THAT(module.functions,
              ElementsAre(Key("counts"), Key("f"), Key("through")));
  EXPECT_THAT(module.globals, ElementsAre(Key("counted"), Key("other")));
  EXPECT_THAT(module.structs, ElementsAre(Key("struct.used")));
  EXPECT_EQ(module.constructors.size(), 2);
}

TEST(ParseModuleTest, WhatIsNeededIsKnown) {
  auto error = [](std::string entry) {
    std::array entries = {std::move(entry)};
    return absl::StrCat(ParseModule(kMuch, entries).status());
  };
  EXPECT_THAT(error("calls"), HasSubstr("unknown: UNIMPLEMENTED: line"));
  EXPECT_THAT(error("of_odd"), HasSubstr("odd: UNIMPLEMENTED: line"));
  EXPECT_THAT(error("of_missing"), HasSubstr("missing"));
  EXPECT_THAT(error("of_opaque"),
              HasSubstr("of_opaque: the type struct.opaque: opaque"));
  EXPECT_THAT(error("of_type"), HasSubstr("of_type: the type struct.x: "
                                          "UNIMPLEMENTED: line"));
}

// What runs before may do to a variable whatever it is that is not known.
TEST(ParseModuleTest, WhatRunsBeforeAndIsUnknownIsNeeded) {
  auto parse = [](std::string_view line) {
    return absl::StrCat(
        ParseModule(
            absl::StrCat("@a = global i32 0\n@odd = global fp128 0.0\n"
                         "@five = constant i32 5\n"
                         "define void @g() {\nentry:\n  ret void\n}\n"
                         "define void @runs() {\nentry:\n  ",
                         line,
                         "\n  ret void\n}\n"
                         "define i32 @f() {\nentry:\n"
                         "  %a = load i32, ptr @a\n  ret i32 %a\n}\n"
                         "@llvm.global_ctors = appending global [1 x { i32, "
                         "ptr, ptr }] [{ i32, ptr, ptr } { i32 1, ptr @runs, "
                         "ptr null }]\n"),
            std::array<std::string, 1>{"f"})
            .status());
  };
  // Nor may what the reader does not know of these be left out.
  auto with = [](std::string_view line) {
    return absl::StrCat(
        ParseModule(absl::StrCat("@a = global i32 0\n"
                                 "define void @f() {\nentry:\n  ret void\n}\n",
                                 line),
                    std::array<std::string, 1>{"f"})
            .status());
  };
  EXPECT_THAT(with("@llvm.global_dtors = appending global [1 x { i32, ptr, ptr "
                   "}] [{ i32, ptr, ptr } { i32 1, ptr @f, ptr null }]\n"),
              HasSubstr("a appending"));
  EXPECT_THAT(with("@llvm.global_ctors = appending global [1 x { i32, ptr, ptr "
                   "}] [{ i32, ptr, ptr } { i32 1, ptr @f, ptr @a }]\n"),
              HasSubstr("a constructor with data"));
  EXPECT_EQ(with("@llvm.used = appending global [1 x ptr] [ptr @f]\n"), "OK");
  EXPECT_EQ(with("@llvm.compiler.used = appending global [1 x ptr] [ptr @f]\n"),
            "OK");
  // What a linker has to keep is a list that no code reads, and so it is none
  // of the variables of a whole program.
  ASSERT_OK_AND_ASSIGN(
      Module module,
      ParseModule("@llvm.used = appending global [1 x ptr] [ptr @f]\n"
                  "@llvm.compiler.used = appending global [1 x ptr] [ptr @f], "
                  "section \"llvm.metadata\"\n"
                  "define void @f() {\nentry:\n  ret void\n}\n"));
  EXPECT_THAT(module.globals, IsEmpty());
  EXPECT_THAT(parse("store i32 1, ptr @odd"), HasSubstr("odd: UNIMPLEMENTED"));
  EXPECT_EQ(parse("call void @g()"), "OK");
  EXPECT_EQ(parse("%b = load i32, ptr @five"), "OK");
}

TEST(ParseModuleTest, WhatIsNotNeededMayHaveNoEnd) {
  std::array entries = {std::string("f")};
  constexpr std::string_view kF = "define void @f() {\nentry:\n  ret void\n}\n";
  for (std::string_view rest :
       {"define what", "define void @g() {\nentry:\n  what"}) {
    ASSERT_OK_AND_ASSIGN(Module module,
                         ParseModule(absl::StrCat(kF, rest), entries));
    EXPECT_THAT(module.functions, ElementsAre(Key("f")));
  }
}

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

TEST(ParseModuleTest, ReadsACoroutine) {
  ASSERT_OK_AND_ASSIGN(
      Module module,
      ParseModule("declare token @llvm.coro.save(ptr)\n"
                  "declare i8 @llvm.coro.suspend(token, i1)\n"
                  "declare void @llvm.coro.end(ptr, i1, token)\n" +
                  WithBody("%b = alloca i32, align 4, !coro.outside.frame !5\n"
                           "  %c = call token @llvm.coro.save(ptr null)\n"
                           "  %d = call i8 @llvm.coro.suspend(token %c, i1 0)\n"
                           "  call void @llvm.coro.end(ptr null, i1 0, token "
                           "none)\n"
                           "  ret i32 0")));
  const std::vector<Instruction> &read =
      module.functions.at("f").blocks[0].instructions;
  TypeRef token = Known(read[1].type);
  EXPECT_EQ(token->kind, Type::Kind::kToken);
  EXPECT_EQ(SizeOf(token), 0);
  EXPECT_EQ(AlignmentOf(token), 1);
  EXPECT_EQ(WidthOf(token), 0);
  EXPECT_EQ(read[2].operands[0].name, "c");
  EXPECT_EQ(read[3].operands[2].kind, Value::Kind::kUndefined);
}

TEST(ParseModuleTest, StoresAnAddressInAStructAlone) {
  ASSERT_OK_AND_ASSIGN(
      Module module,
      ParseModule(
          WithBody("store volatile { i64, ptr } { i64 5, ptr @f }, ptr %p, "
                   "align 16\n  ret i32 0")));
  const std::vector<Instruction> &read =
      module.functions.at("f").blocks[0].instructions;
  ASSERT_EQ(read.size(), 5);
  EXPECT_EQ(read[1].operands[0].number, 5);
  EXPECT_EQ(read[1].alignment, 16);
  const Instruction &place = read[2];
  EXPECT_EQ(place.code, Code::kAddress);
  EXPECT_EQ(place.operands[0].name, "p");
  EXPECT_EQ(place.operands[1].number, 0);
  EXPECT_EQ(place.operands[2].number, 1);
  EXPECT_EQ(read[3].code, Code::kStore);
  EXPECT_EQ(read[3].operands[0].name, "f");
  EXPECT_EQ(read[3].operands[1].name, place.result);
  EXPECT_EQ(read[3].alignment, 8);
  EXPECT_TRUE(read[3].is_volatile);
  EXPECT_NE(read[0].result, place.result);
  // It has the alignment of its type if it does not say one.
  ASSERT_OK_AND_ASSIGN(
      module, ParseModule(WithBody("store { i64, ptr } { i64 5, ptr @f }, ptr "
                                   "%p\n  ret i32 0")));
  EXPECT_EQ(module.functions.at("f").blocks[0].instructions[1].alignment, 8);
}

// What clang writes with all warnings on, and for the functions of a library.
TEST(ParseModuleTest, ReadsWhatALargeProgramHas) {
  ASSERT_OK_AND_ASSIGN(
      Module module,
      ParseModule("$group = comdat any\n"
                  "declare i1 @is(x86_fp80, i32)\n"
                  "define weak_odr i1 @f(x86_fp80 %0, ptr %p, i1 %1) "
                  "comdat($group) align 2 {\n"
                  "  %3 = alloca x86_fp80, align 16\n"
                  "  %4 = getelementptr i8, ptr %p, i64 1, !nosanitize !5\n"
                  "  store i8 0, ptr %4, align 1, !nosanitize !5\n"
                  "  br i1 %1, label %5, label %6\n"
                  "5:\n"
                  "  %r = call i1 @is(x86_fp80 %0, /* (nan) */ i32 3)\n"
                  "  br label %6\n"
                  "6:\n"
                  "  %s = phi i1 [ %r, %5 ], [ %1, %2 ]\n"
                  "  ret i1 %s\n}\n"));
  const Function &function = module.functions.at("f");
  ASSERT_EQ(function.blocks.size(), 3);
  EXPECT_EQ(function.block_index.at("2"), 0);
  EXPECT_EQ(function.block_index.at("5"), 1);
  EXPECT_EQ(function.block_index.at("6"), 2);
  TypeRef type = Known(function.blocks[0].instructions[0].type);
  EXPECT_EQ(WidthOf(type), 80);
  EXPECT_EQ(SizeOf(type), 16);
  EXPECT_EQ(AlignmentOf(type), 16);
  EXPECT_EQ(function.blocks[1].instructions[0].operands[1].number, 3);
}

TEST(ParseProgramTest, AlsoReadsWhatALinkerMayReplace) {
  constexpr std::string_view kWeak =
      "@hook = weak hidden global ptr null\n@own = global i32 0\n"
      "define weak noundef zeroext i1 @f() {\nentry:\n  ret i1 true\n}\n"
      "define void @g() {\nentry:\n  ret void\n}\n";
  ASSERT_OK_AND_ASSIGN(Module module, ParseProgram(kWeak));
  EXPECT_THAT(module.replaceable, ElementsAre("f", "hook"));
  EXPECT_EQ(module.functions.at("f").blocks.size(), 1);
  EXPECT_EQ(module.functions.at("f").extension, Extension::kUnsigned);
  EXPECT_TRUE(module.globals.at("hook").is_defined);
  // For a claim of some functions it is not known.
  ASSERT_OK_AND_ASSIGN(
      module, ParseWhatIsKnown(
                  absl::StrCat(kWeak,
                               "define void @h() {\nentry:\n  call i1 @f()\n"
                               "  ret void\n}\n"),
                  std::array{std::string("h")}));
  EXPECT_THAT(module.unread, ElementsAre(Pair("f", HasSubstr("weak"))));
  EXPECT_FALSE(ParseProgram("define void @f() {\nentry:\n  what\n}").ok());
}

TEST(ParseWhatIsKnownTest, WhatIsNotKnownIsListed) {
  constexpr std::string_view kText =
      "@llvm.global_ctors = appending global [1 x { i32, ptr, ptr }] "
      "[{ i32, ptr, ptr } { i32 1, ptr @first, ptr null }]\n"
      "@here = global i32 0\n@perhaps = extern_weak global i32\n"
      "declare extern_weak void @perhaps_too()\n"
      "define void @first() {\nentry:\n  ret void\n}\n"
      "define void @odd() {\nentry:\n  what\n}\n"
      "define void @calls() {\nentry:\n  call void @odd()\n  ret void\n}\n";
  std::vector<std::string> calls = {"calls"};
  EXPECT_FALSE(ParseModule(kText, calls).ok());
  ASSERT_OK_AND_ASSIGN(Module module, ParseWhatIsKnown(kText, calls));
  EXPECT_THAT(module.unread,
              ElementsAre(Pair("odd", HasSubstr("the instruction what"))));
  // What calls it finds it.
  EXPECT_TRUE(module.functions.at("odd").blocks.empty());
  EXPECT_TRUE(module.constructors.empty());
  EXPECT_THAT(module.weak, ElementsAre("perhaps", "perhaps_too"));
  std::vector<std::string> odd = {"odd"};
  EXPECT_THAT(absl::StrCat(ParseWhatIsKnown(kText, odd).status()),
              HasSubstr("the instruction what"));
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
        // A pointer that looks like a function of LLVM's.
        "define void @f(ptr %\"llvm.assume\") {\nentry:\n"
        "  call void %\"llvm.assume\"()\n  ret void\n}",
        // Several addresses.
        "define ptr @f(ptr %p) {\nentry:\n"
        "  %q = getelementptr i8, ptr %p, <2 x i64> splat (i64 1)\n"
        "  ret ptr %q\n}",
        // Past the end, or before the start.
        "@b = global ptr getelementptr inbounds (i32, ptr @a, i64 2)",
        "@b = global ptr getelementptr inbounds (i32, ptr @a, i64 -1)",
        "define ptr @f() {\nentry:\n"
        "  ret ptr getelementptr inbounds (i32, ptr @a, i64 2)\n}",
        // Promises of an address without the one on its end.
        "define ptr @f(ptr %p, i64 %i) {\nentry:\n"
        "  %q = getelementptr nuw i8, ptr %p, i64 %i\n  ret ptr %q\n}",
        "@b = global ix 0", "@b = local i32 0", "@b = global i32 none",
        "@b = global ptr getelementptr (i32, ptr @a, i64 undef)",
        "@b = global ptr getelementptr (i32, ptr @a)",
        "@b = global ptr getelementptr (i32, ptr null, i64 1)",
        "@b = global ptr getelementptr (%struct.a, ptr @a, i64 0, i32 2)",
        "@b = global ptr getelementptr (i32, ptr @a, i64 0, i32 0)",
        "@b = global ptr getelementptr (i32, ptr @a, i64 0",
        "@b = global [3 x i8] c\"a\\2\"", "@b = global [3 x i8] c\"a\\zz\"",
        "@b = global [2 x i8] c\"abc\"", "@b = global [2 x i8] c",
        "@b = global ptr ptrtoint (ptr @a to i32)",
        "@b = global i64 ptrtoint (ptr x to i64)",
        "@b = global i64 ptrtoint (ptr @a to ix)",
        "@b = global i64 ptrtoint (i32 5 to i64)", "@b = alias ix, ptr @a",
        // Each is the other.
        "@b = alias i32, ptr @c\n@c = alias i32, ptr @b\n@d = global ptr @b",
        "@b = appending global [1 x ptr] [ptr @a]",
        "define void @f() {\nentry:\n  call void asm \"nop\"",
        "define void @f() {\nentry:\n  call void asm \"nop\"\n}",
        "@b = global ptr inttoptr (i64 5, ptr)", "@b = alias i32, i32 5",
        "@b = alias i32 ptr @a", "@b = alias i32, ptr null",
        "@llvm.global_ctors = appending global [1 x { i32, ptr, ptr }] [{ i32, "
        "ptr, ptr } { i32 1, ptr @a, ptr @a }]",
        "declare void @f(ptr align(",
        "define i32 @f() {\nentry:\n  ret i32 %b\n}",
        "define ptr @f() {\nentry:\n  ret ptr @b\n}",
        "define void @f() {\nentry:\n  call void @b()\n  ret void\n}",
        "define void @f() {\nentry:\n  br label %next\n}",
        "define void @f() {\nentry:\n  ret void, more\n}",
        "define void @f() {\nentry:\n  callbr void @g() to label %a []\na:\n"
        "  ret void\n}\ndeclare void @g()",
        "define void @f() {\nentry:\n  callbr void asm \"\", \"\"() label %a "
        "[]\na:\n  ret void\n}",
        "define void @f() {\nentry:\n  callbr void asm \"\", \"\"() to "
        "label %a [%a]\na:\n  ret void\n}",
        "define void @f() {\nentry:\n  callbr void asm \"\", \"\"() to "
        "label %b []\n}",
        "define i64 @f() {\nentry:\n  %a = call i64 "
        "@llvm.read_register.i64(metadata !0)\n  ret i64 %a\n}",
        "define i64 @f() {\nentry:\n  %a = call i64 "
        "@llvm.read_register.i64(i64 0)\n  ret i64 %a\n}",
        "define void @f() {\nentry:\n  call void "
        "@llvm.write_register.i64(metadata !0, i64 what)\n  ret void\n}",
        "module asm", "module asm x", "module asm \"\\z\"", "module \"nop\"",
        "module asm(a", "define void @f() {\nentry:\n  ret void more\n}"));

}  // namespace
}  // namespace bedrock
