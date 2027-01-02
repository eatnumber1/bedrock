// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What becomes of assembly that has a stand-in, and that two versions are
// compared without any.
//
// No proof was tried: these are about programs as texts, which ir.h reads, and
// crux-llvm does not end on that.
#include "bedrock/equivalence/stand_ins.h"

#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "bedrock/equivalence/check.h"
#include "bedrock/equivalence/ir.h"
#include "bedrock/equivalence/member_changes.h"
#include "bedrock/equivalence/solver.h"
#include "bedrock/equivalence/spec.h"
#include "bedrock/equivalence/stores.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;
using ::testing::EndsWith;
using ::testing::HasSubstr;

// A text that sets bits, and its stand-in.
constexpr std::string_view kText = R"(
define void @bedrock_assembly_or(ptr %p, i64 %bits, ptr %same) {
entry:
  call void asm "lock orq $1,$0", "=*m,r,*m"(ptr elementtype(i64) %p, i64 %bits, ptr elementtype(i64) %same)
  ret void
}
)";
constexpr std::string_view kStandIn = R"(
define void @bedrock_stand_in_or(ptr %p, i64 %bits, ptr %same) {
entry:
  %old = atomicrmw or ptr %p, i64 %bits seq_cst
  ret void
}
)";
constexpr std::string_view kBegin = R"(
%struct.s = type { ptr, i64, i64 }
define void @f(ptr %s, i64 %n) {
entry:
  %m = getelementptr %struct.s, ptr %s, i32 0, i32 1
  %other = getelementptr %struct.s, ptr %s, i32 0, i32 2
)";
constexpr std::string_view kEnd = "\n  ret void\n}\n";
constexpr std::string_view kOr =
    "\n  call void asm \"lock orq $1,$0\", \"=*m,r,*m\"(ptr elementtype(i64) "
    "%m, i64 4, ptr elementtype(i64) %m)";
constexpr std::string_view kStore = "\n  store i64 1, ptr %other";

// A program with both, and @f with this body.
std::string Linked(std::string_view body) {
  return absl::StrCat(kText, kStandIn, kBegin, body, kEnd);
}

// What is stored in %m by @f, and then what that takes for granted.
std::string StoresIn(std::string_view program) {
  absl::StatusOr<Module> module = ParseModule(program);
  if (!module.ok()) return absl::StrCat(module.status());
  absl::Status status = UseStandIns(*module);
  if (!status.ok()) return absl::StrCat(status);
  absl::StatusOr<MemberStores> stores = StoresOf(*module, "struct.s", 1);
  if (!stores.ok()) return absl::StrCat(stores.status());
  std::vector<std::string> all;
  for (const auto &[function, changes] : stores->by) {
    for (const MemberChange &change : changes) all.push_back(Text(change));
  }
  EXPECT_EQ(stores->assumed.erase("names"), 1);
  EXPECT_EQ(stores->assumed.erase("objects"), 1);
  return absl::StrCat(absl::StrJoin(all, "; "), " | ",
                      absl::StrJoin(stores->assumed, ", "));
}

TEST(StandInsTest, AreCalledForTheSameText) {
  EXPECT_EQ(StoresIn(Linked(kOr)),
            "bedrock_stand_in_or: atomic at 0 ones 4 | assembly or");
  // One that nothing calls is no longer there.
  EXPECT_EQ(StoresIn(Linked("")), " | ");
}

TEST(StandInsTest, AreNotCalledForAnother) {
  // Another text, another promise of what it changes, another size.
  for (
      std::string_view other :
      {R"(call void asm "orq $1,$0", "=*m,r,*m"(ptr elementtype(i64) %m, i64 4, ptr elementtype(i64) %m))",
       R"(call void asm "lock orq $1,$0", "=*m,r,*m,~{memory}"(ptr elementtype(i64) %m, i64 4, ptr elementtype(i64) %m))",
       R"(call void asm "lock orq $1,$0", "=*m,r,*m"(ptr elementtype(i32) %m, i64 4, ptr elementtype(i32) %m))",
       R"(call void asm "lock orq $1,$0", "=*m,r,*m"(ptr elementtype(i64) %m, i32 4, ptr elementtype(i64) %m))",
       R"(%r = call i64 asm "lock orq $1,$0", "=*m,r,*m"(ptr elementtype(i64) %m, i64 4, ptr elementtype(i64) %m))"}) {
    EXPECT_THAT(StoresIn(Linked(other)),
                HasSubstr("others ffffffffffffffff | assembly"))
        << other;
  }
}

TEST(StandInsTest, AreRefusedIfTheyAreNoneOfTheirText) {
  constexpr std::string_view kNone = "no bedrock_stand_in_or that is given";
  EXPECT_THAT(StoresIn(absl::StrCat(kText, kBegin, kEnd)), HasSubstr(kNone));
  EXPECT_THAT(StoresIn(absl::StrCat(
                  kText, "declare void @bedrock_stand_in_or(ptr, i64, ptr)\n",
                  kBegin, kEnd)),
              HasSubstr(kNone));
  EXPECT_THAT(StoresIn(absl::StrCat(kText, R"(
define void @bedrock_stand_in_or(ptr %p, i64 %bits) {
entry:
  ret void
}
)",
                                    kBegin, kEnd)),
              HasSubstr(kNone));
  EXPECT_THAT(StoresIn(absl::StrCat(kText, R"(
define i64 @bedrock_stand_in_or(ptr %p, i64 %bits, ptr %same) {
entry:
  ret i64 0
}
)",
                                    kBegin, kEnd)),
              HasSubstr(kNone));
  EXPECT_THAT(StoresIn(absl::StrCat(R"(
define void @bedrock_assembly_or(ptr %p, i64 %bits) {
entry:
  ret void
}
)",
                                    kStandIn, kBegin, kEnd)),
              HasSubstr("bedrock_assembly_or has 0 texts in assembly"));
}

// A text with two operands of one type, which are given to it in this order.
std::string ExchangeOf(std::string_view stores, std::string_view operands) {
  return absl::StrCat(R"(
define void @bedrock_assembly_swap(ptr %p, i64 %now, i64 %old) {
entry:
  %p.addr = alloca ptr
  %now.addr = alloca i64
  %old.addr = alloca i64
  store ptr %p, ptr %p.addr)",
                      stores, R"(
  %0 = load ptr, ptr %p.addr
  %1 = load i64, ptr %now.addr
  %2 = load i64, ptr %old.addr
  call void asm "swap", "=*m,r,r"(ptr elementtype(i64) %0, )",
                      operands, R"()
  ret void
}
define void @bedrock_stand_in_swap(ptr %p, i64 %now, i64 %old) {
entry:
  ret void
}
)",
                      kBegin, kEnd);
}

TEST(StandInsTest, AreRefusedIfTheOperandsAreNotInOrder) {
  constexpr std::string_view kStores =
      "\n  store i64 %now, ptr %now.addr\n  store i64 %old, ptr %old.addr";
  constexpr std::string_view kError = "bedrock_assembly_swap does not give";
  EXPECT_EQ(StoresIn(ExchangeOf(kStores, "i64 %1, i64 %2")), " | ");
  EXPECT_THAT(StoresIn(ExchangeOf(kStores, "i64 %2, i64 %1")),
              HasSubstr(kError));
  EXPECT_THAT(StoresIn(ExchangeOf(kStores, "i64 %1, i64 7")),
              HasSubstr(kError));
  // What is loaded is not what was given.
  EXPECT_THAT(StoresIn(ExchangeOf(
                  absl::StrCat(kStores, "\n  store i64 0, ptr %old.addr"),
                  "i64 %1, i64 %2")),
              HasSubstr(kError));
}

// A text that is given its parameter, if `store` keeps that. Two variables of
// the program have the names of registers.
std::string KeepOf(std::string_view store) {
  return absl::StrCat(R"(
@p = global i64 0
@p.addr = global ptr null
define void @bedrock_assembly_keep(ptr %p) {
entry:
  %p.addr = alloca ptr
  )",
                      store, R"(
  %0 = load ptr, ptr %p.addr
  call void asm "keep", "=*m"(ptr elementtype(i64) %0)
  ret void
}
define void @bedrock_stand_in_keep(ptr %p) {
entry:
  ret void
}
)",
                      kBegin, kEnd);
}

TEST(StandInsTest, AreRefusedIfWhatHasTheNameOfAParameterIsNone) {
  constexpr std::string_view kError = "bedrock_assembly_keep does not give";
  EXPECT_EQ(StoresIn(KeepOf("store ptr %p, ptr %p.addr")), " | ");
  EXPECT_THAT(StoresIn(KeepOf("store ptr @p, ptr %p.addr")), HasSubstr(kError));
  EXPECT_THAT(StoresIn(KeepOf("store ptr %p, ptr @p.addr")), HasSubstr(kError));
}

// As clang writes what Linux has for these. What they do not store is not in
// the list, and what it says of them is.
TEST(StandInsTest, KnowTheTextsOfLinux) {
  ASSERT_OK_AND_ASSIGN(std::string library, ReadFileToString(PROGRAM_PATH));
  EXPECT_EQ(StoresIn(absl::StrCat(library, kBegin, R"(
  %r = call i8 asm sideeffect " btq  $2,$1", "={@ccc},*m,Ir,~{memory},~{dirflag},~{fpsr},~{flags}"(ptr elementtype(i64) %m, i64 %n))",
                                  kEnd)),
            " | assembly test_bit");
  using NameAndCall = std::pair<std::string_view, std::string_view>;
  for (
      auto [name, call] : std::
          initializer_list<NameAndCall>{{"or_byte",
                                         R"(  call void asm sideeffect "lock orb ${1:b},$0", "=*m,iq,*m,~{memory},~{dirflag},~{fpsr},~{flags}"(ptr elementtype(i8) %m, i32 2, ptr elementtype(i8) %m))"},
                                        {"and_byte",
                                         R"(  call void asm sideeffect "lock andb ${1:b},$0", "=*m,iq,*m,~{dirflag},~{fpsr},~{flags}"(ptr elementtype(i8) %m, i32 -3, ptr elementtype(i8) %m))"},
                                        {"increment",
                                         R"(  call void asm sideeffect "lock incl $0", "=*m,*m,~{memory},~{dirflag},~{fpsr},~{flags}"(ptr elementtype(i32) %m, ptr elementtype(i32) %m))"},
                                        {"increment_long",
                                         R"(  call void asm sideeffect "lock incq $0", "=*m,*m,~{memory},~{dirflag},~{fpsr},~{flags}"(ptr elementtype(i64) %m, ptr elementtype(i64) %m))"},
                                        {"decrement",
                                         R"(  call void asm sideeffect "lock decl $0", "=*m,*m,~{memory},~{dirflag},~{fpsr},~{flags}"(ptr elementtype(i32) %m, ptr elementtype(i32) %m))"},
                                        {"decrement_to_0",
                                         R"(  %r = call i8 asm sideeffect "lock decl $0", "=*m,={@cce},*m,~{memory},~{dirflag},~{fpsr},~{flags}"(ptr elementtype(i32) %m, ptr elementtype(i32) %m))"},
                                        {"add_long",
                                         R"(  call void asm sideeffect "lock addq $1, $0", "=*m,er,*m,~{memory},~{dirflag},~{fpsr},~{flags}"(ptr elementtype(i64) %m, i64 %n, ptr elementtype(i64) %m))"},
                                        {"subtract_long_to_0",
                                         R"(  %r = call i8 asm sideeffect "lock subq $2, $0", "=*m,={@cce},er,*m,~{memory},~{dirflag},~{fpsr},~{flags}"(ptr elementtype(i64) %m, i64 %n, ptr elementtype(i64) %m))"},
                                        {"fetch_add",
                                         R"(  %r = call i32 asm sideeffect "lock xaddl $0, $1", "=r,=*m,0,*m,~{memory},~{cc},~{dirflag},~{fpsr},~{flags}"(ptr elementtype(i32) %m, i32 1, ptr elementtype(i32) %m))"},
                                        {"fetch_add_long",
                                         R"(  %r = call i64 asm sideeffect "lock xaddq ${0:q}, $1", "=r,=*m,0,*m,~{memory},~{cc},~{dirflag},~{fpsr},~{flags}"(ptr elementtype(i64) %m, i64 %n, ptr elementtype(i64) %m))"},
                                        {"exchange",
                                         R"(  %r = call ptr asm sideeffect "xchgq ${0:q}, $1", "=r,=*m,0,*m,~{memory},~{cc},~{dirflag},~{fpsr},~{flags}"(ptr elementtype(ptr) %m, ptr null, ptr elementtype(ptr) %m))"},
                                        {"compare_exchange", R"(  %r = call ptr asm sideeffect "lock cmpxchgq $2, $1", "={ax},=*m,r,0,*m,~{memory},~{dirflag},~{fpsr},~{flags}"(ptr elementtype(i64) %m, ptr %s, ptr null, ptr elementtype(i64) %m))"},
                                        {"test_and_set_bit",
                                         R"(  %r = call i8 asm sideeffect "lock  btsq  $2, $0", "=*m,={@ccc},Ir,*m,~{memory},~{dirflag},~{fpsr},~{flags}"(ptr elementtype(i64) %m, i64 %n, ptr elementtype(i64) %m))"},
                                        {"test_and_clear_bit",
                                         R"(  %r = call i8 asm sideeffect "lock  btrq  $2, $0", "=*m,={@ccc},Ir,*m,~{memory},~{dirflag},~{fpsr},~{flags}"(ptr elementtype(i64) %m, i64 %n, ptr elementtype(i64) %m))"}}) {
    EXPECT_THAT(StoresIn(absl::StrCat(library, kBegin, call, kEnd)),
                EndsWith(absl::StrCat(" | assembly ", name)));
  }
}

TEST(StandInsTest, RestOnWhatTheProofIsOverIfThereIsOne) {
  EXPECT_EQ(StoresIn(absl::StrCat(Linked(kOr),
                                  "\n; by crux: assembly or over cpu x\n")),
            "bedrock_stand_in_or: atomic at 0 ones 4 | cpu x");
  // Of another text it says nothing.
  EXPECT_EQ(StoresIn(absl::StrCat(Linked(kOr),
                                  "\n; by crux: assembly and over cpu x\n")),
            "bedrock_stand_in_or: atomic at 0 ones 4 | assembly or");
}

// One that only reads, but as Linux's `btq` says that it may change all memory.
// Of its stand-in nothing is left to compare.
constexpr std::string_view kTest = R"(
define void @bedrock_assembly_test(ptr %p) {
entry:
  call void asm sideeffect "testq $$1,$0", "*m,~{memory}"(ptr elementtype(i64) %p)
  ret void
}
define void @bedrock_stand_in_test(ptr %p) {
entry:
  %old = load i64, ptr %p
  ret void
}
)";
constexpr std::string_view kReads =
    "\n  call void asm sideeffect \"testq $$1,$0\", \"*m,~{memory}\"(ptr "
    "elementtype(i64) %m)";

// It follows into both, as far as they are called.
constexpr std::string_view kSpec = R"(
entry f
inline bedrock_stand_in_or
inline bedrock_stand_in_test
)";

std::string ProgramWith(std::string_view body) {
  return absl::StrCat(kTest, Linked(body));
}

absl::StatusOr<bool> Compared(const Module &before, const Module &now) {
  ASSIGN_OR_RETURN(Spec spec, ParseSpec(kSpec));
  Solver solver(Z3_PATH);
  ASSIGN_OR_RETURN(Report report, Compare(before, now, spec, solver, {}));
  return report.same();
}

// Whether @f with the body `now` is the same as with the body `before`. Both
// are linked with the stand-ins.
absl::StatusOr<bool> IsSame(std::string_view before, std::string_view now) {
  ASSIGN_OR_RETURN(Module old_module, ParseModule(ProgramWith(before)));
  ASSIGN_OR_RETURN(Module new_module, ParseModule(ProgramWith(now)));
  return Compared(old_module, new_module);
}

class TwoVersionsTest : public testing::TestWithParam<std::string_view> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(TwoVersionsTest, HaveTheSameAssemblyInTheSameOrder) {
  std::string_view text = GetParam();
  std::string before = absl::StrCat(text, kStore);
  EXPECT_THAT(IsSame(before, before), IsOkAndHolds(true));
  // It is left out, done twice, and moved over a store to another address.
  EXPECT_THAT(IsSame(before, kStore), IsOkAndHolds(false));
  EXPECT_THAT(IsSame(before, absl::StrCat(text, before)), IsOkAndHolds(false));
  EXPECT_THAT(IsSame(before, absl::StrCat(kStore, text)), IsOkAndHolds(false));
  // With stand-ins neither may be compared.
  ASSERT_OK_AND_ASSIGN(Module program, ParseModule(ProgramWith(before)));
  Module used = program;
  ASSERT_THAT(UseStandIns(used), IsOk());
  EXPECT_THAT(Compared(used, program),
              StatusIs(absl::StatusCode::kInvalidArgument));
  EXPECT_THAT(Compared(program, used),
              StatusIs(absl::StatusCode::kInvalidArgument));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(All, TwoVersionsTest, testing::Values(kOr, kReads));

}  // namespace
}  // namespace bedrock
