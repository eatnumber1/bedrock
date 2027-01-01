// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Who changes a member of a struct, by how its address is made.
//
// No proof was tried, for the reason in ir_test.cc: each reads a program.
#include "bedrock/equivalence/stores.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "bedrock/equivalence/ir.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::testing::HasSubstr;

// What is asked for is member 1 of %struct.s, the flags at byte 8.
constexpr std::string_view kProgram = R"(
%struct.s = type { ptr, i64, [2 x i64] }
%struct.outer = type { i64, %struct.s }
%struct.other = type { i64, i64 }
%struct.links = type { ptr, ptr }
@one = global %struct.s zeroinitializer
@number = global i64 0
@large = global %struct.outer zeroinitializer
@many = global [2 x %struct.s] zeroinitializer
@keep = global ptr null
declare void @outside(ptr)
declare ptr @outside_same(ptr)
declare { ptr, i64 } @outside_pair(ptr)
declare ptr @memcpy(ptr, ptr, i64)
declare ptr @__memcpy(ptr, ptr, i64)
declare ptr @memmove(ptr, ptr, i64)
declare ptr @__memmove(ptr, ptr, i64)
declare ptr @memset(ptr, i32, i64)
declare ptr @__memset(ptr, i32, i64)
declare void @llvm.lifetime.start.p0(ptr)
declare void @llvm.va_start.p0(ptr)
declare i64 @llvm.expect.i64(i64, i64)
declare ptr @llvm.threadlocal.address.p0(ptr)
declare void @llvm.memset.p0.i64(ptr, i8, i64, i1)
declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, i1)
declare ptr @llvm.launder.invariant.group.p0(ptr)
; It is read before the others, and names another struct.
define void @a(ptr %x) {
entry:
  %0 = getelementptr %struct.links, ptr %x, i32 0, i32 1
  store ptr null, ptr %0
  ret void
}
define void @set(i64 %bit, ptr %flags) {
entry:
  %flags.addr = alloca ptr
  store ptr %flags, ptr %flags.addr
  %0 = load ptr, ptr %flags.addr
  %1 = atomicrmw or ptr %0, i64 %bit seq_cst
  ret void
}
define i64 @look(ptr %flags) {
entry:
  %0 = load i64, ptr %flags
  ret i64 %0
}
define ptr @flags_of(ptr %x) {
entry:
  %0 = getelementptr %struct.s, ptr %x, i32 0, i32 1
  ret ptr %0
}
define i64 @number_of(ptr %x) {
entry:
  %0 = getelementptr %struct.s, ptr %x, i32 0, i32 1
  %1 = ptrtoint ptr %0 to i64
  ret i64 %1
}
define ptr @leaks() {
entry:
  %0 = alloca i64
  ret ptr %0
}
define void @more(ptr %x, ...) {
entry:
  ret void
}
define void @has_copy(ptr byval(%struct.s) %x) {
entry:
  ret void
}
define ptr @same(ptr %x) {
entry:
  ret ptr %x
}
define void @first(ptr %x) {
entry:
  %0 = getelementptr %struct.other, ptr %x, i32 0, i32 0
  store i64 1, ptr %0
  ret void
}
define void @fill_first(ptr %x, ptr %y) {
entry:
  %0 = getelementptr %struct.links, ptr %x, i32 0, i32 0
  store ptr %y, ptr %0
  ret void
}
define ptr @next(ptr %x) {
entry:
  %0 = load ptr, ptr %x
  ret ptr %0
}
define void @give(ptr %x) {
entry:
  call void @outside(ptr %x)
  ret void
}
define void @f(ptr %p, ptr %q, i1 %c, i64 %n) {
entry:
  %var = alloca ptr
  %s = alloca %struct.s
  %other = alloca %struct.other
)";

// The functions that change the member in `program`, each with where, and what
// is assumed beside what always is.
std::string StoresIn(std::string_view program,
                     std::string_view type = "struct.s", size_t member = 1) {
  absl::StatusOr<Module> module = ParseModule(program);
  if (!module.ok()) return absl::StrCat(module.status());
  absl::StatusOr<MemberStores> stores = StoresOf(*module, type, member);
  if (!stores.ok()) return absl::StrCat(stores.status());
  EXPECT_EQ(stores->assumed.erase("names"), 1);
  EXPECT_EQ(stores->assumed.erase("objects"), 1);
  std::vector<std::string> by;
  for (const auto &[function, where] : stores->by) {
    by.push_back(absl::StrCat(function, ":", absl::StrJoin(where, "+")));
  }
  return absl::StrCat(absl::StrJoin(by, " "), "; ",
                      absl::StrJoin(stores->assumed, ", "));
}

constexpr std::string_view kMember =
    "%m = getelementptr %struct.s, ptr %p, i32 0, i32 1\n";
constexpr std::string_view kEnd = "\nret void\n}\n";

// Of @f with this body, in which %m is the address of the member.
std::string Stores(std::string_view body) {
  return StoresIn(absl::StrCat(kProgram, kMember, body, kEnd));
}

TEST(StoresTest, AreThoseOfWhoNamesTheMember) {
  EXPECT_EQ(Stores(""), "; ");
  EXPECT_EQ(Stores("store i64 1, ptr %m"), "f:f; ");
  EXPECT_EQ(Stores("%r = atomicrmw and ptr %m, i64 1 seq_cst"), "f:f; ");
  EXPECT_EQ(Stores("%r = cmpxchg ptr %m, i64 1, i64 2 seq_cst seq_cst"),
            "f:f; ");
  // In a larger struct.
  EXPECT_EQ(Stores(R"(
      %r = getelementptr %struct.outer, ptr %p, i32 0, i32 1, i32 1
      store i64 1, ptr %r)"),
            "f:f; ");
  // Of a variable of the program.
  EXPECT_EQ(Stores("store i64 1, ptr getelementptr (i8, ptr @one, i64 8)"),
            "f:f; ");
  EXPECT_EQ(Stores("store i64 1, ptr getelementptr (i8, ptr @large, i64 16)"),
            "f:f; ");
  EXPECT_EQ(Stores("store i64 1, ptr getelementptr (i8, ptr @many, i64 40)"),
            "f:f; ");
}

TEST(StoresTest, AReadOrAnotherMemberIsNone) {
  EXPECT_EQ(Stores("%r = load i64, ptr %m"), "; ");
  EXPECT_EQ(Stores("%r = icmp eq ptr %m, null"), "; ");
  EXPECT_EQ(Stores("call void @llvm.lifetime.start.p0(ptr %m)"), "; ");
  EXPECT_EQ(Stores("store i64 1, ptr getelementptr (i8, ptr @one, i64 16)"),
            "; ");
  EXPECT_EQ(Stores(R"(
      %r = getelementptr %struct.s, ptr %p, i32 0, i32 0
      store ptr null, ptr %r)"),
            "; ");
  EXPECT_EQ(Stores(R"(
      %r = getelementptr %struct.s, ptr %p, i32 0, i32 2, i64 1
      store i64 1, ptr %r)"),
            "; ");
  EXPECT_EQ(Stores(R"(
      %r = getelementptr i8, ptr %q, i64 0
      store i8 1, ptr %r)"),
            "; ");
  EXPECT_EQ(Stores(R"(
      %r = getelementptr i64, ptr %q, i64 1
      store i64 1, ptr %r)"),
            "; ");
  EXPECT_EQ(Stores("call void @outside(ptr @a)"), "; ");
}

TEST(StoresTest, FollowsTheAddress) {
  // Through what the program calls.
  EXPECT_EQ(Stores("call void @set(i64 1, ptr %m)"), "f:set; ");
  EXPECT_EQ(Stores("%r = call i64 @look(ptr %m)"), "; ");
  EXPECT_EQ(Stores(R"(
      %r = call ptr @same(ptr %m)
      store i64 1, ptr %r)"),
            "f:f; ");
  EXPECT_EQ(Stores(R"(
      %r = call ptr @flags_of(ptr %p)
      store i64 1, ptr %r)"),
            "f:f; ");
  // One that is not read may give it back.
  EXPECT_EQ(Stores(R"(
      %r = call ptr @outside_same(ptr %m)
      store i64 1, ptr %r)"),
            "f:f; outside outside_same");
  EXPECT_EQ(Stores(R"(
      store ptr %m, ptr %var
      %r = call ptr @outside_same(ptr %var)
      store i64 1, ptr %r)"),
            "f:f; outside outside_same");
  EXPECT_EQ(Stores(R"(
      %r = call { ptr, i64 } @outside_pair(ptr %m)
      %r1 = extractvalue { ptr, i64 } %r, 0
      store i64 1, ptr %r1)"),
            "f:f; outside outside_pair");
  EXPECT_EQ(Stores(R"(
      %r = call ptr %q(ptr %m)
      store i64 1, ptr %r)"),
            "f:f; address f");
  EXPECT_EQ(Stores(R"(
      %r = call ptr asm "", "=r,0"(ptr %m)
      store i64 1, ptr %r)"),
            "f:f; address f, assembly");
  // Through what LLVM calls.
  EXPECT_EQ(Stores(R"(
      %r = call ptr @llvm.launder.invariant.group.p0(ptr %m)
      store i64 1, ptr %r)"),
            "f:f; ");
  EXPECT_EQ(Stores(R"(
      %r = call ptr @llvm.threadlocal.address.p0(ptr %m)
      store i64 1, ptr %r)"),
            "f:f; ");
  EXPECT_EQ(Stores(R"(
      %r = ptrtoint ptr %m to i64
      %r1 = call i64 @llvm.expect.i64(i64 %r, i64 0)
      %r2 = or i64 %r1, 1
      %r3 = inttoptr i64 %r2 to ptr
      store i64 1, ptr %r3)"),
            "f:f; bytes f");
  // Through a variable on the stack.
  EXPECT_EQ(Stores(R"(
      store ptr %m, ptr %var
      %r = load ptr, ptr %var
      store i64 1, ptr %r)"),
            "f:f; ");
  // Through registers.
  EXPECT_EQ(Stores(R"(
      %r = select i1 %c, ptr %m, ptr %q
      store i64 1, ptr %r)"),
            "f:f; ");
  EXPECT_EQ(Stores(R"(
      %r = insertvalue { ptr, i64 } poison, ptr %m, 0
      %r1 = extractvalue { ptr, i64 } %r, 0
      store i64 1, ptr %r1)"),
            "f:f; ");
  EXPECT_EQ(Stores(R"(
      %r = insertelement <2 x ptr> poison, ptr %m, i32 0
      %r1 = shufflevector <2 x ptr> %r, <2 x ptr> poison, <2 x i32> <i32 0, i32 0>
      %r2 = extractelement <2 x ptr> %r1, i32 1
      store i64 1, ptr %r2)"),
            "f:f; ");
  EXPECT_EQ(Stores(R"(
      %r = freeze ptr %m
      br label %next
      next:
      %r1 = phi ptr [ %r, %entry ]
      fence seq_cst
      store i64 1, ptr %r1
      switch i64 %n, label %end [ i64 1, label %never ]
      never:
      unreachable
      end:)"),
            "f:f; ");
}

// Two ways lead to one address, and only one of them is known.
TEST(StoresTest, AnAddressFromElsewhereMayBeThatOfTheStruct) {
  for (std::string_view from : {
           "load ptr, ptr %q",
           "getelementptr %struct.outer, ptr %p, i32 0, i32 1",
           "getelementptr %struct.outer, ptr @large, i32 0, i32 1",
           "call ptr @outside_same(ptr null)",
           "call ptr @next(ptr %q)",
           "call ptr %q()",
           "atomicrmw xchg ptr %q, ptr null seq_cst",
           "freeze ptr @one",
       }) {
    std::string both = absl::StrCat(
        "%l = ", from, "\n%r = select i1 %c, ptr %other, ptr %l\n");
    EXPECT_EQ(Stores(absl::StrCat(both, R"(
        call void @llvm.memset.p0.i64(ptr %r, i8 0, i64 16, i1 false))")),
              "; clear f")
        << from;
    EXPECT_EQ(Stores(absl::StrCat(both, R"(
        %r1 = getelementptr i8, ptr %r, i64 8
        store i64 1, ptr %r1)")),
              "; bytes f")
        << from;
    EXPECT_EQ(Stores(absl::StrCat(both, "store ptr %m, ptr %r")), "; address f")
        << from;
  }
  // One that is known to have the member is enough.
  EXPECT_EQ(Stores(R"(
      %l = load ptr, ptr %q
      %r = select i1 %c, ptr %l, ptr %s
      call void @llvm.memset.p0.i64(ptr %r, i8 0, i64 16, i1 false))"),
            "f:f; ");
}

TEST(StoresTest, AVariableThatOthersReachMayHoldAnyAddress) {
  auto after = [](std::string_view what) {
    return Stores(absl::StrCat("store ptr %other, ptr %var\n", what, R"(
        %r = load ptr, ptr %var
        call void @llvm.memset.p0.i64(ptr %r, i8 0, i64 16, i1 false))"));
  };
  EXPECT_EQ(after(""), "; ");
  EXPECT_EQ(after("call void @outside(ptr %var)"), "; clear f");
  EXPECT_EQ(after("call void %q(ptr %var)"), "; clear f");
  EXPECT_EQ(after("call void @llvm.va_start.p0(ptr %var)"), "; clear f");
  EXPECT_EQ(after("store ptr %var, ptr %q"), "; clear f");
  EXPECT_EQ(after("call void @set(i64 1, ptr %var)"), "; clear f");
  EXPECT_EQ(after("call void @fill_first(ptr %var, ptr %q)"), "; clear f");
  EXPECT_EQ(after(R"(
      call void @llvm.memcpy.p0.p0.i64(ptr %var, ptr %q, i64 8, i1 false))"),
            "; clear f");
  EXPECT_EQ(after(R"(
      call void asm sideeffect "#", "=*m"(ptr elementtype(ptr) %var))"),
            "; assembly, clear f");
}

TEST(StoresTest, AWholeStructHasTheMember) {
  EXPECT_EQ(Stores(R"(
      %r = load %struct.s, ptr %q
      store %struct.s %r, ptr %s)"),
            "f:f; ");
  EXPECT_EQ(
      Stores("call void @llvm.memset.p0.i64(ptr %s, i8 0, i64 32, i1 false)"),
      "f:f; ");
  EXPECT_EQ(Stores(R"(
      %r = alloca %struct.outer
      call void @llvm.memset.p0.i64(ptr %r, i8 0, i64 40, i1 false))"),
            "f:f; ");
  EXPECT_EQ(Stores(R"(
      %r = alloca [2 x %struct.s]
      call void @llvm.memset.p0.i64(ptr %r, i8 0, i64 64, i1 false))"),
            "f:f; ");
  EXPECT_EQ(
      Stores("call void @llvm.memset.p0.i64(ptr @one, i8 0, i64 %n, i1 false)"),
      "f:f; ");
  EXPECT_EQ(Stores(R"(
      %r = getelementptr %struct.outer, ptr %p, i32 0, i32 1
      call void @llvm.memcpy.p0.p0.i64(ptr %r, ptr %q, i64 32, i1 false))"),
            "f:f; ");
  EXPECT_EQ(Stores(R"(
      %r = select i1 %c, ptr %s, ptr %other
      call void @llvm.memset.p0.i64(ptr %r, i8 0, i64 16, i1 false))"),
            "f:f; ");
  // Who is called gets a copy.
  EXPECT_EQ(Stores("call void @has_copy(ptr byval(%struct.s) %s)"), "f:f; ");
  // Beside it, or too small.
  EXPECT_EQ(Stores("call void @llvm.memset.p0.i64(ptr getelementptr (i8, ptr "
                   "@one, i64 16), i8 0, i64 16, i1 false)"),
            "; ");
  EXPECT_EQ(Stores("call void @llvm.memcpy.p0.p0.i64(ptr %other, ptr %q, i64 "
                   "16, i1 false)"),
            "; ");
}

// A kernel is built without builtins, so they are calls of functions that are
// not in it.
TEST(StoresTest, MemoryFunctionsAreKnownByTheirNames) {
  EXPECT_EQ(Stores("%r = call ptr @memcpy(ptr %s, ptr %q, i64 32)"), "f:f; ");
  EXPECT_EQ(Stores("%r = call ptr @__memcpy(ptr %s, ptr %q, i64 32)"), "f:f; ");
  EXPECT_EQ(Stores("%r = call ptr @memmove(ptr %s, ptr %q, i64 32)"), "f:f; ");
  EXPECT_EQ(Stores("%r = call ptr @__memmove(ptr %s, ptr %q, i64 32)"),
            "f:f; ");
  EXPECT_EQ(Stores("%r = call ptr @memset(ptr %s, i32 0, i64 32)"), "f:f; ");
  EXPECT_EQ(Stores("%r = call ptr @__memset(ptr %s, i32 0, i64 32)"), "f:f; ");
  EXPECT_EQ(Stores("%r = call ptr @memset(ptr %q, i32 0, i64 32)"),
            "; clear f");
  EXPECT_EQ(Stores("%r = call ptr @memcpy(ptr %q, ptr %s, i64 32)"),
            "; copy f");
  // It gives the address back.
  EXPECT_EQ(Stores(R"(
      %r = call ptr @memset(ptr %m, i32 0, i64 8)
      store i64 1, ptr %r)"),
            "f:f; ");
}

TEST(StoresTest, AssemblyMayChangeWhatItIsGiven) {
  EXPECT_EQ(Stores(R"(
      call void asm sideeffect "incq $0", "=*m"(ptr elementtype(i64) %m))"),
            "f:f; assembly");
  EXPECT_EQ(Stores(R"(
      call void asm sideeffect "#", "=*m"(ptr elementtype(%struct.s) %s))"),
            "f:f; assembly");
  EXPECT_EQ(Stores(R"(
      call void asm sideeffect "#", "=*m"(ptr elementtype(i64) %q))"),
            "; assembly");
  EXPECT_EQ(Stores(R"(
      call void asm sideeffect "#", "=*m"(ptr elementtype({ i64, i64 }) %q))"),
            "; assembly, copy f");
  EXPECT_EQ(Stores(R"(
      call void asm sideeffect "#", "r"(ptr %m))"),
            "; address f, assembly");
}

TEST(StoresTest, WhatIsNotFollowedIsLeftToProve) {
  EXPECT_EQ(Stores("store ptr %m, ptr @keep"), "; address f");
  EXPECT_EQ(Stores("store ptr %m, ptr %q"), "; address f");
  EXPECT_EQ(Stores("store <2 x i64> <i64 1, i64 2>, ptr %q"), "; copy f");
  EXPECT_EQ(Stores("call void %q(ptr %m)"), "; address f");
  EXPECT_EQ(Stores("call void (ptr, ...) @more(ptr %q, ptr %m)"),
            "; address f");
  // In a variable that goes there, or in one that is in it.
  EXPECT_EQ(Stores(R"(
      store ptr %m, ptr %var
      call void @outside(ptr %var))"),
            "; outside outside");
  EXPECT_EQ(Stores(R"(
      %r = alloca ptr
      store ptr %m, ptr %var
      store ptr %var, ptr %r
      call void @outside(ptr %r))"),
            "; outside outside");
  EXPECT_EQ(Stores(R"(
      store ptr %m, ptr %var
      %r = call i64 @look(ptr %var))"),
            "; address f");
  EXPECT_EQ(Stores(R"(
      store ptr %m, ptr %var
      call void @llvm.memcpy.p0.p0.i64(ptr %q, ptr %var, i64 8, i1 false))"),
            "; address f, copy f");
}

// Who calls it is not known, so nobody has what it gives back.
TEST(StoresTest, WhatIsCalledThroughAPointerLeavesWhatItReturns) {
  EXPECT_EQ(Stores("store ptr @flags_of, ptr @keep"), "; address flags_of");
  EXPECT_EQ(Stores("call void @give(ptr @flags_of)"), "; address flags_of");
  // Who makes an address of the number has a line for that.
  EXPECT_EQ(Stores("store ptr @number_of, ptr @keep"), "; ");
  EXPECT_EQ(StoresIn(absl::StrCat(
                kProgram, kEnd, "@calls = global [1 x ptr] [ptr @flags_of]\n")),
            "; address flags_of");
}

TEST(StoresTest, OneOutsideMayStoreWhatItIsGiven) {
  EXPECT_EQ(Stores("call void @outside(ptr %m)"), "; outside outside");
  EXPECT_EQ(Stores("call void @outside(ptr %s)"), "; outside outside");
  EXPECT_EQ(Stores(R"(
      %r = getelementptr %struct.outer, ptr %p, i32 0, i32 1
      call void @outside(ptr %r))"),
            "; outside outside");
  EXPECT_EQ(Stores("call void @give(ptr %m)"), "; outside outside");
  EXPECT_EQ(Stores("call void @number(ptr %m)"), "; outside number");
}

TEST(StoresTest, BytesAreLeftToProve) {
  EXPECT_EQ(Stores(R"(
      %r = getelementptr i8, ptr %q, i64 8
      store i64 1, ptr %r)"),
            "; bytes f");
  EXPECT_EQ(Stores(R"(
      %r = getelementptr i8, ptr %q, i64 8
      call void @outside(ptr %r))"),
            "; bytes f");
  EXPECT_EQ(Stores(R"(
      %r = getelementptr i8, ptr @number, i64 %n
      store i64 1, ptr %r)"),
            "; bytes f");
  EXPECT_EQ(Stores(R"(
      %r = getelementptr i8, ptr %s, i64 8
      store i64 1, ptr %r)"),
            "f:f; bytes f");
  EXPECT_EQ(Stores(R"(
      %r = inttoptr i64 %n to ptr
      store i64 1, ptr %r)"),
            "; bytes f");
  EXPECT_EQ(Stores(R"(
      %r = getelementptr i8, ptr null, i64 %n
      store i64 1, ptr %r)"),
            "; bytes f");
  EXPECT_EQ(Stores("store i64 1, ptr inttoptr (i64 4096 to ptr)"), "; bytes f");
  // Only read, or in another variable.
  EXPECT_EQ(Stores(R"(
      %r = getelementptr i8, ptr %q, i64 8
      %r1 = load i64, ptr %r)"),
            "; ");
  EXPECT_EQ(Stores(R"(
      %r = getelementptr i8, ptr %other, i64 8
      store i64 1, ptr %r)"),
            "; ");
}

TEST(StoresTest, AnAddressThatEndsAtAnotherNameIsLeftToProve) {
  EXPECT_EQ(Stores("call void @first(ptr %m)"), "; names f");
  EXPECT_EQ(Stores(R"(
      %r = getelementptr i8, ptr %q, i64 -8
      %r1 = getelementptr %struct.other, ptr %r, i32 0, i32 1
      store i64 1, ptr %r1)"),
            "; names f");
  EXPECT_EQ(Stores(R"(
      %r = getelementptr %struct.other, ptr %other, i32 0, i32 1
      store i64 1, ptr %r)"),
            "; ");
  EXPECT_EQ(Stores(R"(
      %r = call ptr @leaks()
      store i64 1, ptr %r)"),
            "; ");
}

TEST(StoresTest, MoreThanWhatIsNamedIsLeftToProve) {
  // Less than the member, and still a part of it.
  EXPECT_EQ(StoresIn(absl::StrCat(kProgram, kMember, R"(
      call void @llvm.memset.p0.i64(ptr %m, i8 0, i64 12, i1 false))",
                                  kEnd),
                     "struct.s", 2),
            "; clear f");
  EXPECT_EQ(
      Stores("call void @llvm.memset.p0.i64(ptr %q, i8 0, i64 4, i1 false)"),
      "; clear f");
  EXPECT_EQ(Stores(R"(
      %r = getelementptr %struct.outer, ptr %p, i32 0, i32 0
      store i128 0, ptr %r)"),
            "; copy f");
  EXPECT_EQ(Stores(R"(
      %r = getelementptr %struct.s, ptr %p, i32 0, i32 0
      call void @llvm.memset.p0.i64(ptr %r, i8 0, i64 16, i1 false))"),
            "; clear f");
  EXPECT_EQ(
      Stores(
          "call void @llvm.memset.p0.i64(ptr @number, i8 0, i64 16, i1 false)"),
      "; clear f");
  EXPECT_EQ(Stores("call void @llvm.memset.p0.i64(ptr getelementptr (i8, ptr "
                   "@number, i64 16), i8 0, i64 %n, i1 false)"),
            "; clear f");
  EXPECT_EQ(Stores("call void @llvm.memset.p0.i64(ptr %other, i8 0, i64 %n, i1 "
                   "false)"),
            "; clear f");
  EXPECT_EQ(
      Stores("call void @llvm.memset.p0.i64(ptr %q, i8 0, i64 %n, i1 false)"),
      "; clear f");
  EXPECT_EQ(Stores(R"(
      %r = load %struct.other, ptr %other
      store %struct.other %r, ptr %q)"),
            "; copy f");
}

// What a struct in the member is used by is part of it, and a union or bytes
// may have any struct in them.
TEST(StoresTest, AMemberMayHoldWhatIsNamedLater) {
  constexpr std::string_view kTypes = R"(
%union.any = type { i64 }
%struct.holds = type { i32, %struct.outer, %union.any, [16 x i8], i64 }
define void @name_s(ptr %x) {
entry:
  %0 = getelementptr %struct.s, ptr %x, i32 0, i32 1
  store i64 1, ptr %0
  ret void
}
define void @g(ptr %p) {
entry:
  %m = getelementptr %struct.holds, ptr %p, i32 0, i32 )";
  auto stores = [&](size_t member) {
    return StoresIn(absl::StrCat(kProgram, kEnd, kTypes, member,
                                 "\ncall void @name_s(ptr %m)", kEnd),
                    "struct.holds", member);
  };
  EXPECT_EQ(stores(1), "g:name_s; ");
  EXPECT_EQ(stores(2), "g:name_s; ");
  EXPECT_EQ(stores(3), "g:name_s; ");
  EXPECT_EQ(stores(4), "; names g");
}

// As set_bit is for all that has flags: each caller has its own line, and who
// gives it something else has none.
TEST(StoresTest, AHelperMixesNoCallers) {
  EXPECT_EQ(StoresIn(absl::StrCat(kProgram, kMember, R"(
  call void @set(i64 1, ptr %m)
  ret void
}
define void @also(ptr %p) {
entry:
  %m = getelementptr %struct.s, ptr %p, i32 0, i32 1
  call void @set(i64 2, ptr %m)
  ret void
}
define void @elsewhere() {
entry:
  call void @set(i64 2, ptr @number)
  ret void
}
)")),
            "also:set f:set; ");
}

TEST(StoresTest, AVariableMayBeginWithTheAddress) {
  EXPECT_EQ(StoresIn(absl::StrCat(
                kProgram,
                "ret void\n}\n@table = global ptr getelementptr (i8, ptr "
                "@one, i64 8)\n")),
            "; variable table");
}

TEST(StoresTest, IsRefusedWhereItIsNotKnown) {
  constexpr std::string_view kUnread = R"(
%struct.s = type { ptr, i64 }
define void @f() {
entry:
  call void @odd()
  ret void
}
define void @odd() {
entry:
  what
}
)";
  std::vector<std::string> entries = {"f"};
  ASSERT_OK_AND_ASSIGN(Module module, ParseWhatIsKnown(kUnread, entries));
  EXPECT_EQ(StoresOf(module, "struct.s", 1).status().code(),
            absl::StatusCode::kFailedPrecondition);
  EXPECT_EQ(StoresOf(module, "struct.s", 2).status().code(),
            absl::StatusCode::kNotFound);
  EXPECT_EQ(StoresOf(module, "struct.none", 0).status().code(),
            absl::StatusCode::kNotFound);
}

TEST(StoresTest, OfABaseWithoutItsClassNothingIsKnown) {
  constexpr std::string_view kBase = "%class.a.base = type { ptr, i64 }\n";
  EXPECT_THAT(StoresIn(kBase, "class.a.base", 1), HasSubstr("only a base"));
}

}  // namespace
}  // namespace bedrock
