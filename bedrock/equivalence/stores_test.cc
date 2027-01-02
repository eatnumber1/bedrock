// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Who changes a member of a struct, by how its address is made.
//
// No proof was tried, for the reason in ir_test.cc: each reads a program.
#include "bedrock/equivalence/stores.h"

#include <array>
#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/container/btree_set.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "bedrock/equivalence/ir.h"
#include "bedrock/equivalence/member_changes.h"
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
declare i64 @outside_number()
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
declare token @llvm.coro.id(i32, ptr, ptr, ptr)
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
                     std::string_view type = "struct.s", size_t member = 1,
                     std::span<const AddressRange> no_objects = {},
                     std::span<const std::string> distances = {}) {
  absl::StatusOr<Module> module = ParseModule(program);
  if (!module.ok()) return absl::StrCat(module.status());
  absl::StatusOr<MemberStores> stores =
      StoresOf(*module, type, member, no_objects, distances);
  if (!stores.ok()) return absl::StrCat(stores.status());
  EXPECT_EQ(stores->assumed.erase("names"), 1);
  EXPECT_EQ(stores->assumed.erase("objects"), 1);
  std::vector<std::string> by;
  for (const auto &[function, changes] : stores->by) {
    absl::btree_set<std::string> where;
    for (const MemberChange &change : changes) where.insert(change.where);
    by.push_back(absl::StrCat(function, ":", absl::StrJoin(where, "+")));
  }
  return absl::StrCat(absl::StrJoin(by, " "), "; ",
                      absl::StrJoin(stores->assumed, ", "));
}

// What is stored in the member in `program`, each change with its function.
std::string ChangesIn(std::string_view program, size_t member = 1) {
  absl::StatusOr<Module> module = ParseModule(program);
  if (!module.ok()) return absl::StrCat(module.status());
  absl::StatusOr<MemberStores> stores = StoresOf(*module, "struct.s", member);
  if (!stores.ok()) return absl::StrCat(stores.status());
  std::vector<std::string> all;
  for (const auto &[function, changes] : stores->by) {
    for (const MemberChange &change : changes) {
      all.push_back(absl::StrCat(function, " ", Text(change)));
    }
  }
  return absl::StrJoin(all, "; ");
}

constexpr std::string_view kMember =
    "%m = getelementptr %struct.s, ptr %p, i32 0, i32 1\n";
constexpr std::string_view kEnd = "\nret void\n}\n";

// Of @f with this body, in which %m is the address of the member.
std::string Stores(std::string_view body) {
  return StoresIn(absl::StrCat(kProgram, kMember, body, kEnd));
}

// Who reads the member, each with where, then where its address goes on, and
// what is assumed of the reads alone. @f has this body.
std::string Reads(std::string_view body,
                  std::span<const AddressRange> no_objects = {}) {
  absl::StatusOr<Module> module =
      ParseModule(absl::StrCat(kProgram, kMember, body, kEnd));
  if (!module.ok()) return absl::StrCat(module.status());
  absl::StatusOr<MemberStores> stores =
      StoresOf(*module, "struct.s", 1, no_objects);
  if (!stores.ok()) return absl::StrCat(stores.status());
  std::vector<std::string> by;
  for (const auto &[function, where] : stores->reads) {
    by.push_back(absl::StrCat(function, ":", absl::StrJoin(where, "+")));
  }
  return absl::StrCat(absl::StrJoin(by, " "), "; ",
                      absl::StrJoin(stores->left, ", "), "; ",
                      absl::StrJoin(stores->assumed_of_reads, ", "));
}

// What @f with this body stores in the member, whose address is %m.
std::string Changes(std::string_view body) {
  return ChangesIn(absl::StrCat(kProgram, kMember, body, kEnd));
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

TEST(ReadsTest, AreThoseOfWhoNamesTheMember) {
  EXPECT_EQ(Reads("store i64 1, ptr %m"), "; ; ");
  EXPECT_EQ(Reads("%r = icmp eq ptr %m, null"), "; ; ");
  EXPECT_EQ(Reads("%r = load i64, ptr %m"), "f:f; ; ");
  EXPECT_EQ(Reads("%r = atomicrmw or ptr %m, i64 1 seq_cst"), "f:f; ; ");
  EXPECT_EQ(Reads("%r = cmpxchg ptr %m, i64 1, i64 2 seq_cst seq_cst"),
            "f:f; ; ");
  EXPECT_EQ(Reads("call void asm \"\", \"*m\"(ptr elementtype(i64) %m)"),
            "f:f; ; ");
  EXPECT_EQ(Reads("%r = call i64 @look(ptr %m)"), "f:look; ; ");
  EXPECT_EQ(Reads(R"(
      %r = getelementptr %struct.s, ptr %p, i32 0, i32 2, i64 1
      %r1 = load i64, ptr %r)"),
            "; ; ");
}

// A copy of the struct has the member, whoever reads it there.
TEST(ReadsTest, ACopyOfTheStructIsOne) {
  EXPECT_EQ(Reads("%r = load %struct.s, ptr %s"), "f:f; ; ");
  EXPECT_EQ(Reads("call void @llvm.memcpy.p0.p0.i64(ptr %q, ptr %s, i64 32, i1 "
                  "false)"),
            "f:f; ; ");
  EXPECT_EQ(Reads("%r = call ptr @memcpy(ptr %q, ptr %s, i64 %n)"), "f:f; ; ");
  EXPECT_EQ(Reads("call void @has_copy(ptr byval(%struct.s) %s)"), "f:f; ; ");
  EXPECT_EQ(Reads(R"(
      %r = getelementptr %struct.outer, ptr %p, i32 0, i32 1
      call void @llvm.memcpy.p0.p0.i64(ptr %q, ptr %r, i64 32, i1 false))"),
            "f:f; ; ");
  // Nobody knows what is there.
  EXPECT_EQ(Reads("call void @llvm.memcpy.p0.p0.i64(ptr %s, ptr %q, i64 32, i1 "
                  "false)"),
            "; ; copy f");
  EXPECT_EQ(Reads("%r = load %struct.s, ptr %q"), "; ; copy f");
  EXPECT_EQ(Reads(R"(
      %r = getelementptr i8, ptr %q, i64 8
      %r1 = load i64, ptr %r)"),
            "; ; bytes f");
}

// Who has the address from there may read the member at any time.
TEST(ReadsTest, WhereTheAddressIsNotFollowedIsSaid) {
  EXPECT_EQ(Reads("call void @outside(ptr %m)"), "; outside outside; ");
  EXPECT_EQ(Reads("call void @outside(ptr %s)"), "; outside outside; ");
  EXPECT_EQ(Reads("call void %q(ptr %m)"), "; address f; ");
  EXPECT_EQ(Reads("store ptr %m, ptr @keep"), "; address f; ");
  // As an integer.
  EXPECT_EQ(Reads(R"(
      %r = ptrtoint ptr %m to i64
      store i64 %r, ptr %q)"),
            "; address f; ");
  // In the frame of a coroutine.
  EXPECT_EQ(Reads(R"(
      store ptr %m, ptr %var
      %r = call token @llvm.coro.id(i32 16, ptr %var, ptr null, ptr null))"),
            "; outside llvm.coro.id; ");
  // In a struct that is copied.
  EXPECT_EQ(Reads(R"(
      store ptr %m, ptr %other
      call void @llvm.memcpy.p0.p0.i64(ptr %q, ptr %other, i64 16, i1 false))"),
            "; address f; ");
}

// Where it is used, nothing is known of it yet.
TEST(StoresTest, AnAddressMayBeMadeFurtherDown) {
  EXPECT_EQ(Stores(R"(
      br label %makes
    uses:
      store %struct.other zeroinitializer, ptr %made
      br label %last
    makes:
      %made = getelementptr %struct.other, ptr %other, i32 0
      br label %uses
    last:)"),
            "; ");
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
  // Not if a register has that name.
  EXPECT_EQ(Stores(R"(
      %memcpy = load ptr, ptr %q
      %r = call ptr %memcpy(ptr %m, ptr %q, i64 8))"),
            "; address f");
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

// As container_of of Linux does.
TEST(StoresTest, AConstantNumberOfBytesBackIsTheStartOfAStruct) {
  constexpr std::string_view kBack = R"(
      %r = getelementptr i8, ptr %q, i64 -16
      store i64 1, ptr %r)";
  EXPECT_EQ(Stores(kBack), "; starts");
  std::string program = absl::StrCat(kProgram, kBack, kEnd);
  // Which is where the member is.
  EXPECT_EQ(StoresIn(program, "struct.s", 0), "; bytes f");
  // The struct may be in the member, but not one that is larger.
  EXPECT_EQ(StoresIn(program, "struct.outer", 1), "; bytes f");
  EXPECT_EQ(StoresIn(absl::StrCat(kProgram, R"(
      %r = getelementptr i8, ptr %q, i64 -40
      store i64 1, ptr %r)",
                                  kEnd),
                     "struct.outer", 1),
            "; starts");
  // From there on, or by what nobody knows.
  EXPECT_EQ(Stores(R"(
      %r = getelementptr i8, ptr %q, i64 -16
      %r1 = getelementptr i8, ptr %r, i64 8
      store i64 1, ptr %r1)"),
            "; bytes f, starts");
  EXPECT_EQ(Stores(R"(
      %r = sub i64 0, %n
      %r1 = getelementptr i8, ptr %q, i64 %r
      store i64 1, ptr %r1)"),
            "; bytes f");
  // The address is still one of what it was of.
  EXPECT_EQ(Stores(R"(
      %r = getelementptr i8, ptr %s, i64 -8
      store i64 1, ptr %r)"),
            "f:f; starts");
}

TEST(StoresTest, AnAddressMayBeANumberForAWhile) {
  auto after = [](std::string_view what) {
    return Stores(absl::StrCat("%r = ptrtoint ptr %q to i64\n", what,
                               "\nstore i64 1, ptr %r2"));
  };
  EXPECT_EQ(after("%r2 = inttoptr i64 %r to ptr"), "; ");
  EXPECT_EQ(after(R"(
      %r1 = freeze i64 %r
      %r2 = inttoptr i64 %r1 to ptr)"),
            "; ");
  EXPECT_EQ(Stores(R"(
      %r = ptrtoint ptr %m to i64
      %r1 = inttoptr i64 %r to ptr
      store i64 1, ptr %r1)"),
            "f:f; ");
  // It is another one, or only a part of it.
  EXPECT_EQ(after(R"(
      %r1 = add i64 %r, 8
      %r2 = inttoptr i64 %r1 to ptr)"),
            "; bytes f");
  EXPECT_EQ(after(R"(
      %r1 = ptrtoint ptr %q to i32
      %r2 = inttoptr i32 %r1 to ptr)"),
            "; bytes f");
  // It was in memory.
  EXPECT_EQ(after(R"(
      store i64 %r, ptr %var
      %r1 = load i64, ptr %var
      %r2 = inttoptr i64 %r1 to ptr)"),
            "; bytes f");
}

// source: the number that Linux gives for an address that it has not, and the
// numbers around it: 2 GiB at each end.
constexpr std::array<AddressRange, 2> kNoObjects = {{
    {.low = 0, .high = 0x7fffffff},
    {.low = 0xffffffff80000000, .high = 0xffffffffffffffff},
}};

// As Stores(), where no object lies in kNoObjects. Each @make gives an address
// that it makes of its number, and each @number a number.
std::string StoresBeside(
    std::string_view body,
    std::span<const AddressRange> no_objects = kNoObjects) {
  constexpr std::string_view kMakers = R"(
define internal ptr @make(i64 %n) {
entry:
  %n.addr = alloca i64
  store i64 %n, ptr %n.addr
  %0 = load i64, ptr %n.addr
  %1 = inttoptr i64 %0 to ptr
  ret ptr %1
}
define internal i64 @number_of(ptr %p) {
entry:
  %0 = ptrtoint ptr %p to i64
  ret i64 %0
}
define internal i64 @number_as_it_is(i64 %n) {
entry:
  ret i64 %n
}
define internal i32 @half(i64 %n) {
entry:
  %0 = trunc i64 %n to i32
  ret i32 %0
}
define internal i64 @second(i64 %n, i64 %n2) {
entry:
  ret i64 %n2
}
define internal i64 @error() {
entry:
  ret i64 -22
}
define internal void @store_at(i64 %n) {
entry:
  %0 = inttoptr i64 %n to ptr
  store i64 1, ptr %0
  ret void
}
)";
  return StoresIn(absl::StrCat(kMakers, kProgram, kMember, body, kEnd),
                  "struct.s", 1, no_objects);
}

TEST(StoresTest, ANumberMayBeWhereNoObjectLies) {
  constexpr std::string_view kError = R"(
      %r = call ptr @make(i64 -22)
      store i64 1, ptr %r)";
  EXPECT_EQ(StoresBeside(kError), "; image f");
  EXPECT_EQ(StoresBeside(kError, {}), "; bytes f, bytes store_at");
  EXPECT_EQ(StoresBeside("store i64 1, ptr inttoptr (i64 -22 to ptr)"),
            "; image f");
  EXPECT_EQ(Reads("%r = load i64, ptr inttoptr (i64 -22 to ptr)", kNoObjects),
            "; ; image f");
  // At the ends of the ranges, and just outside of them.
  auto at = [](std::string_view number) {
    return StoresBeside(absl::StrCat("%r = call ptr @make(i64 ", number,
                                     ")\nstore i64 1, ptr %r"));
  };
  EXPECT_EQ(at("-1"), "; image f");
  EXPECT_EQ(at("-2147483648"), "; image f");
  EXPECT_EQ(at("-2147483649"), "; bytes f");
  EXPECT_EQ(at("2147483647"), "; image f");
  EXPECT_EQ(at("2147483648"), "; bytes f");
  // null is no address, as where it is no number.
  EXPECT_EQ(at("0"), "; ");
  // It is given on, or taken for a struct.
  EXPECT_EQ(StoresBeside(R"(
      %r = call ptr @make(i64 -22)
      call void @outside(ptr %r))"),
            "; image f");
  EXPECT_EQ(StoresBeside(R"(
      %r = call ptr @make(i64 -22)
      %r1 = getelementptr %struct.other, ptr %r, i32 0, i32 1
      store i64 1, ptr %r1)"),
            "; image f");
  // A variable is found by its name, wherever it lies.
  EXPECT_EQ(
      StoresBeside("store i64 1, ptr getelementptr (i8, ptr @one, i64 8)"),
      "f:f; ");
  // By bytes it may come anywhere.
  EXPECT_EQ(StoresBeside(R"(
      %r = call ptr @make(i64 -22)
      %r1 = getelementptr i8, ptr %r, i64 %n
      store i64 1, ptr %r1)"),
            "; bytes f, image f");
}

// `of` gives %r, a number of 64 bits, at which 1 is stored.
std::string StoresAtNumber(std::string_view of) {
  return StoresBeside(absl::StrCat(of, "\ncall void @store_at(i64 %r)"));
}

TEST(StoresTest, ANumberOfFewerBitsIsInItsRangeOnEveryWay) {
  EXPECT_EQ(StoresAtNumber(R"(
      %r0 = load i32, ptr %q
      %r = sext i32 %r0 to i64)"),
            "; image f");
  EXPECT_EQ(StoresAtNumber(R"(
      %r0 = load i8, ptr %q
      %r = zext i8 %r0 to i64)"),
            "; image f");
  // It has 4 GiB.
  EXPECT_EQ(StoresAtNumber(R"(
      %r0 = load i32, ptr %q
      %r = zext i32 %r0 to i64)"),
            "; bytes f");
  EXPECT_EQ(StoresAtNumber(R"(
      %r0 = load i33, ptr %q
      %r = sext i33 %r0 to i64)"),
            "; bytes f");
  // One way has another number, or no range at all.
  constexpr std::string_view kExtended = R"(
      %r0 = load i32, ptr %q
      %r1 = sext i32 %r0 to i64)";
  EXPECT_EQ(StoresAtNumber(absl::StrCat(
                kExtended, "\n%r = select i1 %c, i64 %r1, i64 -22")),
            "; image f");
  EXPECT_EQ(StoresAtNumber(absl::StrCat(
                kExtended, "\n%r = select i1 %c, i64 %r1, i64 %n")),
            "; bytes f, image f");
  EXPECT_EQ(StoresAtNumber(absl::StrCat(kExtended, R"(
      br i1 %c, label %a, label %b
      a:
      br label %b
      b:
      %r = phi i64 [ %r1, %entry ], [ %n, %a ])")),
            "; bytes f, image f");
  EXPECT_EQ(StoresAtNumber(absl::StrCat(kExtended, R"(
      %v = alloca i64
      store i64 %r1, ptr %v
      br i1 %c, label %a, label %b
      a:
      store i64 %n, ptr %v
      br label %b
      b:
      %r = load i64, ptr %v)")),
            "; bytes f, image f");
  // It goes around in a loop, or comes from who is called.
  EXPECT_EQ(StoresAtNumber(R"(
      br label %a
      a:
      %r1 = phi i64 [ -22, %entry ], [ %r, %a ]
      %r = select i1 %c, i64 %r1, i64 -4
      br i1 %c, label %a, label %b
      b:)"),
            "; image f");
  EXPECT_EQ(StoresAtNumber("%r = call i64 @error()"), "; image f");
  EXPECT_EQ(StoresAtNumber("%r = call i64 @second(i64 %n, i64 -22)"),
            "; image f");
  EXPECT_EQ(StoresAtNumber("%r = select i1 %c, i64 undef, i64 -22"),
            "; bytes f, image f");
  // Something was done to it.
  EXPECT_EQ(StoresAtNumber(absl::StrCat(kExtended, "\n%r = add i64 %r1, 8")),
            "; bytes f");
}

TEST(StoresTest, AnAddressIsFollowedAsANumber) {
  EXPECT_EQ(StoresAtNumber("%r = ptrtoint ptr %q to i64"), "; ");
  EXPECT_EQ(StoresAtNumber("%r = ptrtoint ptr %m to i64"), "f:store_at; ");
  EXPECT_EQ(StoresAtNumber("%r = call i64 @number_of(ptr %m)"), "f:store_at; ");
  EXPECT_EQ(StoresAtNumber(R"(
      %r0 = call i64 @number_of(ptr %m)
      %r = call i64 @number_as_it_is(i64 %r0))"),
            "f:store_at; ");
  EXPECT_EQ(StoresAtNumber(R"(
      %r0 = ptrtoint ptr %m to i64
      %r1 = call i64 @llvm.expect.i64(i64 %r0, i64 0)
      %r = freeze i64 %r1)"),
            "f:store_at; ");
  // What lies in a variable is a number, and who has its address may change it.
  constexpr std::string_view kKept = R"(
      store ptr %q, ptr %var)";
  EXPECT_EQ(StoresAtNumber(absl::StrCat(kKept, "\n%r = load i64, ptr %var")),
            "; ");
  for (std::string_view change :
       {"call void @outside(ptr %var)", "store i32 1, ptr %var",
        "%r0 = atomicrmw add ptr %var, i64 8 seq_cst",
        "call void @llvm.memset.p0.i64(ptr %var, i8 1, i64 8, i1 false)"}) {
    EXPECT_THAT(StoresAtNumber(absl::StrCat(kKept, "\n", change,
                                            "\n%r = load i64, ptr %var")),
                HasSubstr("bytes f"))
        << change;
  }
  // Of these nothing is known.
  for (std::string_view of :
       {"%r = load i64, ptr %q", "%r = load i64, ptr %other",
        "%r = load i64, ptr null", "%r = call i64 @half(i64 %n)",
        "%r = call i64 @number_as_it_is()", "%r = zext i64 %n to i64",
        "%r0 = zext i64 %n to i128\n%r = trunc i128 %r0 to i64",
        "%r = call i64 @outside_number()", "%r = add i64 %n, 0",
        "%r = mul i64 %n, 1",
        "%r0 = call i32 @half(i64 %n)\n%r = zext i32 %r0 to i64"}) {
    EXPECT_EQ(StoresAtNumber(of), "; bytes f") << of;
  }
}

TEST(StoresTest, WhatIsNotGivenMayBeAnyAddress) {
  EXPECT_EQ(StoresBeside("call void @store_at()"), "; bytes f");
  EXPECT_EQ(Stores("call void @set()"), "; bytes f");
}

// Somebody else may give another number, also one of whom only the address is
// taken.
TEST(StoresTest, WhoIsCalledByOthersMayBeGivenAnyNumber) {
  for (std::string_view is : {"", "internal "}) {
    std::string program = absl::StrCat(
        kProgram, "%r = call ptr @make(i64 -22)\nstore i64 1, ptr %r", kEnd,
        "@table = global ptr @", is.empty() ? "same" : "make", "\ndefine ", is,
        R"(ptr @make(i64 %n) {
entry:
  %0 = inttoptr i64 %n to ptr
  ret ptr %0
})");
    EXPECT_EQ(
        StoresIn(program, "struct.s", 1, kNoObjects),
        is.empty() ? "; bytes f, image f" : "; bytes f, bytes make, image f");
  }
}

// Of @f with this body, where @to_this_cpu and each of @to_cpus lead to a copy.
std::string StoresInCopies(std::string_view body) {
  std::vector<std::string> distances = {"to_this_cpu", "to_cpus"};
  return StoresIn(absl::StrCat(R"(
@to_this_cpu = external global i64
@to_cpus = external global [2 x i64]
@to_others = external global i64
@current = external global ptr
define internal i64 @add_one(i64 %x) {
entry:
  %0 = add i64 %x, 1
  ret i64 %0
}
)",
                               kProgram, kMember, body, kEnd),
                  "struct.s", 1, {}, distances);
}

// As this_cpu_ptr and per_cpu_ptr of Linux make one.
TEST(StoresTest, AnAddressInTheCopyOfACpuIsOneOfTheSamePlace) {
  // Of the sum, which is the same the other way round.
  auto at = [](std::string_view of, std::string_view distance) {
    auto of_sum = [&](std::string_view sum) {
      return StoresInCopies(absl::StrCat(
          "%a = ptrtoint ptr ", of, " to i64\n", distance, "\n%b = add i64 ",
          sum, "\n%r = inttoptr i64 %b to ptr\n", "store i64 1, ptr %r"));
    };
    std::string stores = of_sum("%d, %a");
    EXPECT_EQ(of_sum("%a, %d"), stores);
    return stores;
  };
  constexpr std::string_view kThis = "%d = load i64, ptr @to_this_cpu";
  EXPECT_EQ(at("%q", kThis), "; copies");
  EXPECT_EQ(at("%m", kThis), "f:f; copies");
  EXPECT_EQ(at("%q", R"(%d = call i64 asm "movq %gs:$1, $0", "=r,*m"(ptr )"
                     "elementtype(i64) @to_this_cpu)"),
            "; assembly, copies");
  EXPECT_EQ(at("%q", R"(
      %c0 = getelementptr [2 x i64], ptr @to_cpus, i64 0, i64 %n
      %d = load i64, ptr %c0)"),
            "; copies");
  // It lies in a variable first, which then has the sum.
  constexpr std::string_view kKept = R"(
      %v = alloca i64
      %d0 = load i64, ptr @to_this_cpu
      store i64 %d0, ptr %v
      %c0 = ptrtoint ptr %q to i64
      )";
  constexpr std::string_view kSum = R"(
      %d1 = load i64, ptr %v
      %d2 = add i64 %d1, %c0
      store i64 %d2, ptr %v
      %d3 = load i64, ptr %v
      %r = inttoptr i64 %d3 to ptr
      store i64 1, ptr %r)";
  EXPECT_EQ(StoresInCopies(absl::StrCat(kKept, kSum)), "; copies");
  // Something may have changed it in between.
  for (std::string_view change :
       {"call void @outside(ptr %v)", "store i64 %n, ptr %v",
        "store i32 1, ptr %v", "store i64 1, ptr %q",
        "%d9 = atomicrmw add ptr %v, i64 8 seq_cst",
        "call void @llvm.memset.p0.i64(ptr %v, i8 1, i64 8, i1 false)",
        "call void @llvm.va_start.p0(ptr %v)", "br label %b\nb:"}) {
    EXPECT_THAT(StoresInCopies(absl::StrCat(kKept, change, kSum)),
                HasSubstr("bytes f"))
        << change;
  }
  // As may who has its address, at any time.
  EXPECT_THAT(
      StoresInCopies(absl::StrCat(kKept, kSum, "\nstore ptr %v, ptr %q")),
      HasSubstr("bytes f"));
  // It is no address by itself, nor with another number.
  EXPECT_EQ(StoresInCopies(R"(
      %d = load i64, ptr @to_this_cpu
      %r = inttoptr i64 %d to ptr
      store i64 1, ptr %r)"),
            "; bytes f");
  EXPECT_EQ(at("%q", "%d = load i64, ptr @to_others"), "; bytes f");
  EXPECT_EQ(at("%q", R"(
      %c0 = getelementptr [2 x i64], ptr @to_others, i64 0, i64 %n
      %d = load i64, ptr %c0)"),
            "; bytes f");
  // The address of a variable is a number as it stands.
  auto of_variable = [](std::string_view variable) {
    return StoresInCopies(absl::StrCat(
        "%d = load i64, ptr @to_this_cpu\n%b = add i64 %d, ptrtoint (ptr ",
        variable, " to i64)\n%r = inttoptr i64 %b to ptr\n",
        "store i64 1, ptr %r"));
  };
  EXPECT_EQ(of_variable("@keep"), "; copies");
  EXPECT_EQ(of_variable("getelementptr (i8, ptr @one, i64 8)"), "f:f; copies");
  // Two distances lead to no copy.
  EXPECT_EQ(at("%q", R"(
      %d0 = load i64, ptr @to_this_cpu
      %d1 = load i64, ptr @to_cpus
      %d = add i64 %d0, %d1)"),
            "; bytes f");
  // What is 0 on each way adds nothing to a number.
  EXPECT_EQ(at("null", "%d = load i64, ptr @to_others"), "; bytes f");
  EXPECT_EQ(at("null", kThis), "; copies");
  EXPECT_EQ(at("%q", "%d = select i1 %c, i64 0, i64 0"), "; bytes f");
  EXPECT_EQ(at("%q",
               "%d0 = load i64, ptr @to_this_cpu\n"
               "%d = call i64 @add_one(i64 %d0)"),
            "; bytes f");
}

// It is no longer where no object lies.
TEST(StoresTest, AnErrorHasNoCopy) {
  std::vector<std::string> distances = {"to_this_cpu"};
  for (std::string_view sum : {"%d, -22", "-22, %d"}) {
    EXPECT_EQ(StoresIn(absl::StrCat("@to_this_cpu = external global i64\n",
                                    kProgram, kMember,
                                    "%d = load i64, ptr @to_this_cpu\n"
                                    "%b = add i64 ",
                                    sum,
                                    "\n%r = inttoptr i64 %b to ptr\n"
                                    "store i64 1, ptr %r",
                                    kEnd),
                       "struct.s", 1, kNoObjects, distances),
              "; bytes f");
  }
}

// As `current` of Linux.
TEST(StoresTest, AssemblyMayLoadAnAddressAsANumber) {
  auto from = [](std::string_view operands) {
    return StoresInCopies(absl::StrCat("%d = call i64 asm \"\", ", operands,
                                       "\n%r = inttoptr i64 %d to ptr\n",
                                       "store i64 1, ptr %r"));
  };
  EXPECT_EQ(from("\"=r,i\"(ptr @current)"), "; assembly");
  EXPECT_EQ(from("\"=r,i\"(ptr @to_others)"), "; assembly, bytes f");
  EXPECT_EQ(from("\"=r,i,r\"(ptr @current, i64 %n)"), "; assembly, bytes f");
  EXPECT_EQ(from("\"=r,r\"(ptr %q)"), "; assembly, bytes f");
  EXPECT_EQ(from("\"=r,i\"(ptr @outside)"), "; assembly, bytes f");
}

TEST(StoresTest, AnAddressThatEndsAtAnotherNameIsLeftToProve) {
  EXPECT_EQ(Stores("call void @first(ptr %m)"), "; names f");
  EXPECT_EQ(Stores(R"(
      %r = getelementptr i8, ptr %q, i64 -8
      %r1 = getelementptr %struct.other, ptr %r, i32 0, i32 1
      store i64 1, ptr %r1)"),
            "; starts");
  EXPECT_EQ(Stores(R"(
      %r = getelementptr i8, ptr %q, i64 8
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

TEST(StoresTest, SaysWhichBitsAreStored) {
  EXPECT_EQ(Changes("store i64 5, ptr %m"),
            "f f: store at 0 ones 5 zeros fffffffffffffffa");
  EXPECT_EQ(Changes("store i64 %n, ptr %m"),
            "f f: store at 0 others ffffffffffffffff");
  EXPECT_EQ(Changes("store i1 %c, ptr %m"),
            "f f: store at 0 zeros fe others 1");
  // As clang stores in a bit-field, here in one of the upper half.
  EXPECT_EQ(Changes(R"(
      %r = getelementptr i8, ptr %m, i64 4
      %r1 = load i32, ptr %r
      %r2 = and i32 %r1, -13
      %r3 = or i32 %r2, 4
      store i32 %r3, ptr %r)"),
            "f f: store at 0 ones 400000000 zeros 800000000 kept "
            "fffffff300000000");
  // What was loaded from another struct is not kept.
  EXPECT_EQ(Changes(R"(
      %r = getelementptr %struct.s, ptr %q, i32 0, i32 1
      %r1 = load i64, ptr %r
      %r2 = or i64 %r1, 4
      store i64 %r2, ptr %m)"),
            "f f: store at 0 ones 4 others fffffffffffffffb");
  // Of a member of more than 8 bytes, those that are stored to.
  EXPECT_EQ(ChangesIn(absl::StrCat(kProgram, R"(
      %r = getelementptr %struct.s, ptr %p, i32 0, i32 2, i64 1
      store i64 5, ptr %r)",
                                   kEnd),
                      2),
            "f f: store at 8 ones 5 zeros fffffffffffffffa");
}

// What was loaded is old if something may have changed the member since.
TEST(StoresTest, KeepsABitOnlyIfNothingComesBetween) {
  constexpr std::string_view kKept =
      "f f: store at 0 ones 4 kept fffffffffffffffb";
  constexpr std::string_view kLost =
      "f f: store at 0 ones 4 others fffffffffffffffb";
  auto with = [](std::string_view between) {
    return Changes(absl::StrCat(R"(
      %own = alloca i64
      %r1 = load i64, ptr %m
      %r2 = or i64 %r1, 4
      )",
                                between, "\n store i64 %r2, ptr %m"));
  };
  // Nothing of these changes it: a variable, another place, a question.
  EXPECT_EQ(with(R"(
      store i64 %r2, ptr %own
      %r3 = getelementptr %struct.s, ptr %p, i32 0, i32 0
      store ptr %q, ptr %r3
      %r4 = getelementptr %struct.s, ptr %p, i32 0, i32 2
      store i64 1, ptr %r4
      %r5 = call i64 @llvm.expect.i64(i64 %r2, i64 0)
      %r6 = load i64, ptr %m)"),
            kKept);
  EXPECT_EQ(with("call void @outside(ptr %q)"), kLost);
  EXPECT_EQ(with("call void @llvm.memset.p0.i64(ptr %q, i8 0, i64 8, i1 "
                 "false)"),
            kLost);
  EXPECT_EQ(with("call void @llvm.memcpy.p0.p0.i64(ptr %q, ptr %s, i64 8, i1 "
                 "false)"),
            kLost);
  EXPECT_EQ(with("%r3 = cmpxchg ptr %q, i64 1, i64 2 seq_cst seq_cst"), kLost);
  EXPECT_EQ(with("store i64 1, ptr @number"), kLost);
  EXPECT_EQ(with("%r3 = atomicrmw or ptr %q, i64 1 seq_cst"), kLost);
  EXPECT_EQ(with("store i64 1, ptr %q"), kLost);
  // A part of it, from behind or from before.
  for (std::string_view part : {"i64 7\n store i16", "i64 -4\n store i64"}) {
    EXPECT_EQ(with(absl::StrCat("%r3 = getelementptr i8, ptr %m, ", part,
                                " 1, ptr %r3")),
              absl::StrCat("f f: store others ffffffffffffffff; ", kLost));
  }
  // On one of two ways, and the second time that a loop stores.
  EXPECT_EQ(with(R"(
      br i1 %c, label %changes, label %stores
    changes:
      store i64 1, ptr %q
      br label %stores
    stores:)"),
            kLost);
  EXPECT_EQ(with(R"(
      br label %again
    again:
      br i1 %c, label %changes, label %stores
    changes:
      store i64 1, ptr %q
      br label %again
    stores:)"),
            kLost);
  EXPECT_EQ(with(R"(
      br label %again
    again:
      br i1 %c, label %again, label %stores
    stores:)"),
            kKept);
  // It is loaded again each time.
  EXPECT_EQ(Changes(R"(
      br label %again
    again:
      %r1 = load i64, ptr %m
      %r2 = or i64 %r1, 4
      store i64 %r2, ptr %m
      store i64 1, ptr %q
      br i1 %c, label %again, label %last
    last:)"),
            kKept);
}

TEST(StoresTest, SaysWhatBytesAreFilledWith) {
  EXPECT_EQ(Changes("%r = call ptr @memset(ptr %m, i32 0, i64 8)"),
            "f f: clear zeros ffffffffffffffff");
  // Only the lowest byte of the number counts.
  EXPECT_EQ(Changes("%r = call ptr @memset(ptr %s, i32 261, i64 32)"),
            "f f: clear ones 505050505050505 zeros fafafafafafafafa");
  EXPECT_EQ(Changes("call void @llvm.memset.p0.i64(ptr %m, i8 -1, i64 8, i1 "
                    "false)"),
            "f f: clear ones ffffffffffffffff");
}

TEST(StoresTest, SaysWhatAnAtomicOperationStores) {
  EXPECT_EQ(Changes("%r = atomicrmw or ptr %m, i64 4 seq_cst"),
            "f f: atomic at 0 ones 4");
  EXPECT_EQ(Changes("%r = atomicrmw and ptr %m, i64 -5 seq_cst"),
            "f f: atomic at 0 zeros 4");
  EXPECT_EQ(Changes("%r = atomicrmw xor ptr %m, i64 4 seq_cst"),
            "f f: atomic at 0 others 4");
  EXPECT_EQ(Changes("%r = atomicrmw add ptr %m, i32 4 seq_cst"),
            "f f: atomic at 0 others ffffffff");
  EXPECT_EQ(Changes("%r = atomicrmw xchg ptr %m, i32 4 seq_cst"),
            "f f: atomic at 0 ones 4 zeros fffffffb");
  EXPECT_EQ(Changes("%r = cmpxchg ptr %m, i32 1, i32 4 seq_cst seq_cst"),
            "f f: atomic at 0 ones 4 zeros fffffffb");
}

TEST(StoresTest, SaysWhatAHelperStoresForItsCaller) {
  EXPECT_EQ(Changes("call void @set(i64 4, ptr %m)"),
            "f set: atomic at 0 ones 4");
  // As set_bit of Linux does.
  EXPECT_EQ(
      ChangesIn(absl::StrCat(R"(
define void @set_bit(i64 %bit, ptr %flags) {
entry:
  %0 = ashr i64 %bit, 3
  %1 = getelementptr i8, ptr %flags, i64 %0
  %2 = and i64 %bit, 7
  %3 = trunc i64 %2 to i32
  %4 = shl i32 1, %3
  call void asm "lock orb ${1:b},$0", "=*m,iq,*m"(ptr elementtype(i8) %1, i32 %4, ptr elementtype(i8) %1)
  ret void
}
)",
                             kProgram, kMember, R"(
      call void @set_bit(i64 10, ptr %m)
      call void @set_bit(i64 %n, ptr %m))",
                             kEnd)),
      R"(f set_bit: assembly "lock orb ${1:b},$0" , "=*m,iq,*m" (&1, 4, &1) at 0 others ffffffffffffffff; f set_bit: assembly "lock orb ${1:b},$0" , "=*m,iq,*m" (?, ?, ?) others ffffffffffffffff)");
  // Of a bitmap, assembly may change another word than its operand points to.
  EXPECT_EQ(
      ChangesIn(absl::StrCat(kProgram, R"(
      %r = getelementptr %struct.s, ptr %p, i32 0, i32 2
      call void asm "btsq $1,$0", "*m,r"(ptr elementtype(i64) %r, i64 %n))",
                             kEnd),
                2),
      R"(f f: assembly "btsq $1,$0" , "*m,r" (&0, ?) others ffffffffffffffff)");
  // Each time that it calls itself it may set another bit.
  EXPECT_EQ(ChangesIn(absl::StrCat(R"(
define void @set_all(i64 %bit, ptr %flags) {
entry:
  %0 = atomicrmw or ptr %flags, i64 %bit seq_cst
  %1 = add i64 %bit, 1
  call void @set_all(i64 %1, ptr %flags)
  ret void
}
)",
                                   kProgram, kMember,
                                   "call void @set_all(i64 4, ptr %m)", kEnd)),
            "f set_all: atomic others ffffffffffffffff; f set_all: atomic at 0 "
            "ones 4");
}

// Another file may have declared the function otherwise.
TEST(StoresTest, AnyBitMayBeStoredByAHelperThatIsCalledAsAnother) {
  constexpr std::string_view kAny = "f set: atomic others ffffffffffffffff";
  EXPECT_EQ(Changes("call void @set(i32 4, ptr %m)"), kAny);
  EXPECT_EQ(Changes("call void @set(i64 4, ptr %m, i64 5)"), kAny);
  EXPECT_EQ(ChangesIn(absl::StrCat(R"(
define void @set_first(ptr %flags, i64 %bits) {
entry:
  %0 = atomicrmw or ptr %flags, i64 %bits seq_cst
  ret void
}
)",
                                   kProgram, kMember,
                                   "call void @set_first(ptr %m)", kEnd)),
            "f set_first: atomic others ffffffffffffffff");
}

TEST(StoresTest, AnyBitMayBeStoredWhereItIsNotKnown) {
  constexpr std::string_view kAny = " others ffffffffffffffff";
  EXPECT_EQ(Changes(R"(
      %r = select i1 %c, ptr %m, ptr %q
      store i64 1, ptr %r)"),
            absl::StrCat("f f: store", kAny));
  EXPECT_EQ(Changes(R"(
      %r = getelementptr i8, ptr %m, i64 6
      store i32 1, ptr %r)"),
            absl::StrCat("f f: store", kAny));
  EXPECT_EQ(Changes("store <2 x i32> zeroinitializer, ptr %m"),
            absl::StrCat("f f: store", kAny));
  EXPECT_EQ(Changes("%n32 = trunc i64 %n to i32\n"
                    "%r = call ptr @memset(ptr %m, i32 %n32, i64 8)"),
            absl::StrCat("f f: clear", kAny));
  EXPECT_EQ(Changes("%r = call ptr @memcpy(ptr %s, ptr %q, i64 32)"),
            absl::StrCat("f f: copy", kAny));
  EXPECT_EQ(Changes(R"(
      %r = load %struct.s, ptr %q
      store %struct.s %r, ptr %s
      store %struct.s %r, ptr @one)"),
            absl::StrCat("f f: store", kAny));
  // A memset of the program is one, whatever is in it.
  EXPECT_EQ(
      ChangesIn(absl::StrCat(R"(
%struct.s = type { ptr, i64, [2 x i64] }
define ptr @memset(ptr %to, i32 %byte, i64 %size) {
entry:
  %0 = alloca %struct.s
  %1 = getelementptr %struct.s, ptr %0, i32 0, i32 1
  store i64 %size, ptr %1
  ret ptr %to
}
define void @f(ptr %p) {
entry:
)",
                             kMember,
                             "%r = call ptr @memset(ptr %m, i32 0, i64 "
                             "8)",
                             kEnd)),
      absl::StrCat("f f: clear zeros ffffffffffffffff; memset memset: store at "
                   "0",
                   kAny));
  // The copy that a function is given is made before it stores there.
  EXPECT_EQ(
      ChangesIn(absl::StrCat(R"(
define void @memset_of_copy(ptr byval(%struct.s) %x) {
entry:
  %0 = getelementptr %struct.s, ptr %x, i32 0, i32 1
  store i64 1, ptr %0
  store ptr null, ptr %x
  ret void
}
)",
                             kProgram, kMember,
                             "call void @memset_of_copy(ptr byval(%struct.s) "
                             "%s)",
                             kEnd)),
      absl::StrCat("f f: copy", kAny,
                   "; memset_of_copy memset_of_copy: store at 0 ones 1 zeros "
                   "fffffffffffffffe"));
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
