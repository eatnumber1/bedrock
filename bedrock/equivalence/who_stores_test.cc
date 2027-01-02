// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Which lines of a specification are so, by who changes a member and how.
//
// No proof was tried, for the reason in ir_test.cc: each reads a program.
#include "bedrock/equivalence/who_stores.h"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::testing::Contains;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;

// What is asked for is member 1 of %struct.s, which has 8 bytes, or member 2,
// which has 16.
constexpr std::string_view kProgram = R"(
%struct.s = type { ptr, i64, [2 x i64] }
define void @set(ptr %p) {
entry:
  %m = getelementptr %struct.s, ptr %p, i32 0, i32 1
  %0 = atomicrmw or ptr %m, i64 36028797018963968 seq_cst
  ret void
}
define void @clear(ptr %p) {
entry:
  %m = getelementptr %struct.s, ptr %p, i32 0, i32 1
  %0 = atomicrmw and ptr %m, i64 -36028797018963969 seq_cst
  ret void
}
define void @_ZN1n4keepEPv(ptr %p) {
entry:
  %m = getelementptr %struct.s, ptr %p, i32 0, i32 1
  %0 = load i64, ptr %m
  %1 = or i64 %0, 1
  store i64 %1, ptr %m
  ret void
}
define void @second(ptr %p) {
entry:
  %m = getelementptr %struct.s, ptr %p, i32 0, i32 2, i32 1
  %0 = atomicrmw or ptr %m, i64 2 seq_cst
  ret void
}
)";
constexpr std::string_view kSomewhere = R"(
define void @somewhere(ptr %p, i64 %i) {
entry:
  %m = getelementptr %struct.s, ptr %p, i32 0, i32 2, i64 %i
  %0 = atomicrmw or ptr %m, i64 2 seq_cst
  ret void
}
)";
constexpr std::string_view kAnything = R"(
define void @anything(ptr %p, i64 %x) {
entry:
  %m = getelementptr %struct.s, ptr %p, i32 0, i32 1
  store i64 %x, ptr %m
  ret void
}
)";
constexpr std::string_view kBit = R"(
stores struct.s 1:55 set clear
keeps struct.s 1:55 n::keep
)";

WhoStores Of(std::string_view program, std::string_view spec) {
  absl::StatusOr<WhoStores> report = FindWhoStores(program, spec);
  if (!report.ok()) {
    ADD_FAILURE() << report.status();
    return {};
  }
  return *std::move(report);
}

std::vector<std::string> FailuresOf(std::string_view program,
                                    std::string_view spec) {
  return Of(program, spec).failures;
}

std::string Error(std::string_view spec) {
  return absl::StrCat(FindWhoStores(kProgram, spec).status());
}

TEST(WhoStoresTest, EachBitHasItsFunctions) {
  WhoStores report = Of(kProgram, kBit);
  EXPECT_THAT(report.failures, IsEmpty());
  EXPECT_THAT(
      report.changes,
      ElementsAre("keeps struct.s 1:55 n::keep(void*): _ZN1n4keepEPv: store at "
                  "0 ones 1 kept fffffffffffffffe",
                  "stores struct.s 1:55 clear: clear: atomic at 0 zeros "
                  "80000000000000",
                  "stores struct.s 1:55 set: set: atomic at 0 ones "
                  "80000000000000"));
  // Nobody is asked about what it does not write, and bit 0 is only set.
  EXPECT_THAT(FailuresOf(kProgram,
                         "stores struct.s 1:0 n::keep\nstores struct.s 1:54\n"
                         "keeps struct.s 1:54 n::keep\nstores struct.s 0\n"),
              IsEmpty());
  // What puts the bit back is left to prove.
  EXPECT_THAT(report.pairs, ElementsAre("keeps struct.s 1:55 n::keep(void*)",
                                        "names", "objects"));
}

TEST(WhoStoresTest, OneThatIsInNoLineFails) {
  EXPECT_THAT(FailuresOf(kProgram, "stores struct.s 1:55 set\n"),
              ElementsAre("in no line: stores struct.s 1:55 clear",
                          "in no line: keeps struct.s 1:55 n::keep(void*)"));
  // To put it back is no harmless store, and a store does not put it back.
  EXPECT_THAT(
      FailuresOf(kProgram,
                 "stores struct.s 1:55 set n::keep\nkeeps struct.s 1:55 "
                 "clear\n"),
      ElementsAre("in no line: stores struct.s 1:55 clear",
                  "not so, delete it: stores struct.s 1:55 n::keep(void*)",
                  "in no line: keeps struct.s 1:55 n::keep(void*)",
                  "not so, delete it: keeps struct.s 1:55 clear"));
  EXPECT_THAT(FailuresOf(kProgram, "stores struct.s 0 nobody\n"),
              ElementsAre("not so, delete it: stores struct.s 0 nobody"));
}

TEST(WhoStoresTest, OfAWholeMemberToPutItBackIsToStore) {
  EXPECT_THAT(FailuresOf(kProgram, "stores struct.s 1 set clear\n"),
              ElementsAre("in no line: stores struct.s 1 n::keep(void*)"));
}

TEST(WhoStoresTest, ABitMayBeInALaterWord) {
  constexpr std::string_view kFirst = R"(
define void @first(ptr %p) {
entry:
  %m = getelementptr %struct.s, ptr %p, i32 0, i32 2, i32 0
  %0 = atomicrmw or ptr %m, i64 1 seq_cst
  ret void
}
)";
  EXPECT_THAT(FailuresOf(absl::StrCat(kProgram, kFirst),
                         "stores struct.s 2:0 first\nstores struct.s 2:1\n"
                         "stores struct.s 2:64\nstores struct.s 2:65 second\n"
                         "stores struct.s 2:127\n"),
              IsEmpty());
}

TEST(WhoStoresTest, AnUnknownPlaceCountsForEachBit) {
  EXPECT_THAT(FailuresOf(absl::StrCat(kProgram, kSomewhere),
                         "stores struct.s 2:0\nstores struct.s 2:65 second\n"),
              ElementsAre("in no line: stores struct.s 2:0 somewhere",
                          "in no line: stores struct.s 2:65 somewhere"));
}

TEST(WhoStoresTest, AnUnknownNumberCountsForEachBit) {
  EXPECT_THAT(FailuresOf(absl::StrCat(kProgram, kAnything),
                         absl::StrCat(kBit,
                                      "stores struct.s 1:3\nkeeps "
                                      "struct.s 1:3 n::keep\n")),
              ElementsAre("in no line: stores struct.s 1:3 anything",
                          "in no line: stores struct.s 1:55 anything"));
}

TEST(WhoStoresTest, AssemblyIsReadAsItsStandIn) {
  constexpr std::string_view kAssembly = R"(
; by crux: assembly or over cpu x86_64
define void @bedrock_assembly_or(ptr %p, i64 %bits) {
entry:
  call void asm "lock orq $1,$0", "*m,r"(ptr elementtype(i64) %p, i64 %bits)
  ret void
}
define void @bedrock_stand_in_or(ptr %p, i64 %bits) {
entry:
  %0 = atomicrmw or ptr %p, i64 %bits seq_cst
  ret void
}
define void @mark(ptr %p) {
entry:
  %m = getelementptr %struct.s, ptr %p, i32 0, i32 1
  call void asm "lock orq $1,$0", "*m,r"(ptr elementtype(i64) %m, i64 4)
  ret void
}
)";
  WhoStores report = Of(absl::StrCat(kProgram, kAssembly),
                        "stores struct.s 1:2 mark\nkeeps struct.s 1:2 "
                        "n::keep\n");
  EXPECT_THAT(report.failures, IsEmpty());
  EXPECT_THAT(report.pairs,
              ElementsAre("cpu x86_64", "keeps struct.s 1:2 n::keep(void*)",
                          "names", "objects"));
  // The text without the C that stands for it.
  constexpr std::string_view kAlone = R"(
define void @bedrock_assembly_or(ptr %p) {
entry:
  call void asm "incq $0", "*m"(ptr elementtype(i64) %p)
  ret void
}
)";
  EXPECT_THAT(absl::StrCat(
                  FindWhoStores(absl::StrCat(kProgram, kAlone), kBit).status()),
              HasSubstr("no bedrock_stand_in_or"));
}

// Nothing is known of what the assembly of the program defines but its name.
TEST(WhoStoresTest, WhatAssemblyDefinesIsOutside) {
  constexpr std::string_view kDefined = R"(
module asm ".globl jumps"
    "jumps: jmp elsewhere"
declare void @jumps(ptr)
define void @gives(ptr %p) {
entry:
  %m = getelementptr %struct.s, ptr %p, i32 0, i32 1
  call void @jumps(ptr %m)
  ret void
}
)";
  WhoStores report = Of(absl::StrCat(kProgram, kDefined), kBit);
  EXPECT_THAT(report.failures, IsEmpty());
  EXPECT_THAT(report.pairs, Contains("outside jumps"));
}

TEST(WhoStoresTest, WhatIsLeftHasItsCxxName) {
  constexpr std::string_view kOutside = R"(
declare void @_ZN1n7outsideEPv(ptr)
define void @gives(ptr %p) {
entry:
  %m = getelementptr %struct.s, ptr %p, i32 0, i32 0
  call void @_ZN1n7outsideEPv(ptr %m)
  ret void
}
)";
  EXPECT_THAT(Of(absl::StrCat("module asm \"a: ret\"\n", kProgram, kOutside),
                 "stores struct.s 0\n")
                  .pairs,
              ElementsAre("assembly_of_files", "names", "objects",
                          "outside n::outside(void*)"));
  // And that no linker takes another function in the place of this.
  constexpr std::string_view kWeak =
      "define weak void @hook() {\nentry:\n  ret void\n}\n";
  EXPECT_THAT(Of(absl::StrCat(kProgram, kWeak), "stores struct.s 0\n").pairs,
              ElementsAre("names", "objects", "weak hook"));
}

TEST(WhoStoresTest, WhatIsWrongOrNotReadIsRefused) {
  EXPECT_THAT(Error(""), HasSubstr("no line"));
  EXPECT_THAT(Error("true set\n"), HasSubstr("neither `stores"));
  EXPECT_THAT(Error("stores struct.s\n"), HasSubstr("neither `stores"));
  for (std::string_view place : {"x", "1:", ":1", "1:x", "1:2:3", "-1"}) {
    EXPECT_THAT(
        Error(absl::StrCat("stores struct.s ", place, "\n")),
        HasSubstr(absl::StrCat("neither a member nor MEMBER:BIT: ", place)));
  }
  EXPECT_THAT(Error("keeps struct.s 1 set\n"),
              HasSubstr("what puts back a whole member stores it"));
  EXPECT_THAT(Error("stores struct.s 1:5\nstores struct.s 1:5 set\n"),
              HasSubstr("two lines: stores struct.s 1:5"));
  EXPECT_THAT(Error("stores struct.s 1:64\n"),
              HasSubstr("no such bit: struct.s 1:64 has 8 bytes"));
  EXPECT_THAT(Error("stores struct.s 3\n"), HasSubstr("no member 3"));
  EXPECT_THAT(absl::StrCat(FindWhoStores(absl::StrCat(kProgram,
                                                      "define void @odd() {\n"
                                                      "entry:\n  what\n}\n"),
                                         kBit)
                               .status()),
              HasSubstr("what"));
}

}  // namespace
}  // namespace bedrock
