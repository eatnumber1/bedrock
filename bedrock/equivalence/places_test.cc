// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What an address is that of, by how it is made.
//
// No proof was tried, for the reason in ir_test.cc: each reads a program.
#include "bedrock/equivalence/places.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/nullability.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "bedrock/equivalence/ir.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

constexpr std::string_view kProgram = R"(
%struct.ops = type { i32, ptr, [2 x ptr] }
%struct.twin = type { i32, ptr, [2 x ptr] }
%struct.holds = type { ptr, %struct.ops }
%struct.one = type { ptr }
%struct.small = type { ptr, i32, i32, double }
%union.kind = type { ptr, [8 x i8] }
%struct.tagged = type { i64, %union.kind }
%class.base = type { ptr, i8, [7 x i8] }
%class.base.base = type <{ ptr, i8 }>
%class.derived = type { %class.base.base, [3 x i8], i32 }
%class.base.base.3 = type <{ ptr, i8 }>
%class.numbered = type { %class.base.base.3, [3 x i8], i32 }
%class.lone.base = type <{ ptr, i8 }>
%class.of_lone = type { %class.lone.base, [3 x i8], i32 }
%struct.list = type { ptr, [2 x ptr] }
%struct.many = type { [2000 x ptr], ptr }
@ops = global %struct.ops zeroinitializer
@table = global [4 x %struct.ops] zeroinitializer
@pointers = global [4 x ptr] zeroinitializer
@pair = global %struct.small zeroinitializer
@made = global { i32, ptr } zeroinitializer
@all_made = global [2 x { i32, ptr }] zeroinitializer
define ptr @f(ptr %p, i64 %i) {
entry:
  %held = alloca %struct.holds
  %word = alloca ptr
  %bytes = alloca [16 x i8]
  %pair = alloca { ptr, ptr }
  %tagged = alloca %struct.tagged
  %derived = alloca %class.derived
  %numbered = alloca %class.numbered
  %lone = alloca %class.of_lone
  %many = alloca %struct.many
  ADDRESS
  ret ptr %at
}
)";

struct Address {
  std::string_view made;
  std::string_view parts;
  // source: an address of x86-64.
  uint64_t size = sizeof(void *);
};

class PlacesTest : public testing::TestWithParam<Address> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(PlacesTest, AreByHowTheAddressIsMade) {
  auto [made, expected, size] = GetParam();
  std::string text(kProgram);
  constexpr std::string_view kAddress = "ADDRESS";
  text.replace(text.find(kAddress), kAddress.size(), made);
  ASSERT_OK_AND_ASSIGN(Module module, ParseModule(text));
  const Function &function = module.functions.at("f");
  Places places(module);
  FunctionPlaces in_function(places, function);
  const Value &address =
      function.blocks[0].instructions.back().operands.front();
  std::string found;
  for (const Part &part : in_function.PartsAt(address, size)) {
    absl::StrAppend(&found, found.empty() ? "" : ", ", part.offset, ": ",
                    part.cell.has_value() ? places.names()[*part.cell] : "?");
  }
  EXPECT_EQ(found, expected);
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Places, PlacesTest,
    testing::Values(
        // A member, by what names it.
        Address{"%at = getelementptr %struct.ops, ptr %p, i64 0, i32 1",
                "0: struct.ops 1"},
        Address{"%at = getelementptr %struct.holds, ptr %p, i64 %i, i32 1, "
                "i32 2, i64 %i",
                "0: struct.ops 2"},
        Address{"%at = getelementptr %struct.tagged, ptr %p, i64 0, i32 0",
                "0: struct.tagged 0"},
        // A number that is no address, and the whole of a struct.
        Address{"%at = getelementptr %struct.ops, ptr %p, i64 0, i32 0", "0: ?",
                4},
        Address{"%at = getelementptr %struct.ops, ptr %p, i64 1",
                "0: ?, 8: struct.ops 1, 16: struct.ops 2, 24: struct.ops 2",
                32},
        Address{"%at = getelementptr %struct.small, ptr %p, i64 0",
                "0: struct.small 0, 8: ?", 24},
        Address{"%at = getelementptr %struct.list, ptr %p, i64 0",
                "0: struct.list 0"},
        // More than there is.
        Address{"%at = getelementptr %struct.holds, ptr %p, i64 0, i32 0",
                "0: struct.holds 0, 8: ?", 16},
        // Two with the same members are one.
        Address{"%a = getelementptr %struct.ops, ptr %p, i64 0, i32 1\n"
                "  %b = getelementptr %struct.twin, ptr %p, i64 0, i32 1\n"
                "  %at = getelementptr i8, ptr %b, i64 0",
                "0: struct.twin 1"},
        // What is there, by the object.
        Address{"%at = getelementptr i8, ptr %word, i64 0", "0: f %word"},
        Address{"%at = getelementptr ptr, ptr @pointers, i64 %i",
                "0: @pointers"},
        Address{"%at = getelementptr i8, ptr @ops, i64 8", "0: struct.ops 1"},
        Address{"%at = getelementptr i8, ptr %held, i64 16", "0: struct.ops 1"},
        Address{"%at = getelementptr [4 x %struct.ops], ptr @table, i64 0, "
                "i64 %i",
                "0: ?, 8: struct.ops 1", 16},
        Address{"%a = getelementptr %struct.ops, ptr %p, i64 0, i32 2\n"
                "  %at = getelementptr ptr, ptr %a, i64 1",
                "0: struct.ops 2"},
        // By two names.
        Address{"%at = getelementptr { ptr, ptr }, ptr %held, i64 0, i32 0",
                "0: {} 0, 0: struct.holds 0"},
        Address{"%at = getelementptr %struct.small, ptr %bytes, i64 0, i32 0",
                "0: struct.small 0"},
        // A class as the base of another is the class.
        Address{"%at = getelementptr i8, ptr %derived, i64 0",
                "0: class.base 0"},
        Address{"%at = getelementptr i8, ptr %numbered, i64 0", "0: ?"},
        Address{"%at = getelementptr i8, ptr %lone, i64 0", "0: ?"},
        // What nothing says.
        Address{"%at = getelementptr i8, ptr %p, i64 8", "0: ?"},
        Address{"%at = getelementptr i8, ptr %held, i64 %i", "0: ?"},
        // The first bytes are between two members.
        Address{"%at = getelementptr i8, ptr %held, i64 12", "4: ?"},
        // And here the second half of one.
        Address{"%at = getelementptr i8, ptr %held, i64 20", "0: ?"},
        Address{"%at = getelementptr i8, ptr %held, i64 100", "0: ?"},
        Address{"%at = getelementptr %struct.ops, ptr %held, i64 0, i32 9",
                "0: ?"},
        Address{"%at = getelementptr i64, ptr %held, i64 0, i64 0", "0: ?"},
        Address{"%at = getelementptr i8, ptr %bytes, i64 8", "0: ?"},
        Address{"%at = load ptr, ptr %word", "0: ?"},
        Address{"%at = getelementptr i8, ptr @f, i64 0", "0: ?"},
        Address{"%at = getelementptr i8, ptr @made, i64 8", "0: ?"},
        Address{"%at = getelementptr i8, ptr @all_made, i64 8", "0: ?"},
        Address{"%at = getelementptr i8, ptr %many, i64 0", "0: ?"},
        // What may be a union has members that it does not name.
        Address{"%at = getelementptr i8, ptr %tagged, i64 8", "0: ?"},
        Address{"%at = getelementptr %struct.one, ptr %p, i64 0", "0: ?"},
        Address{"%at = getelementptr %struct.one, ptr %p, i64 0, i32 0",
                "0: struct.one 0"}));

struct Given {
  std::string_view address;  // in the program, or in what `made` makes
  std::string_view scalars;
  std::string_view from;
  std::string_view made = {};
};

class GivenAddressTest : public testing::TestWithParam<Given> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(GivenAddressTest, LeadsToTheseCells) {
  auto [given, scalars, from, made] = GetParam();
  std::string text(kProgram);
  constexpr std::string_view kAddress = "ADDRESS";
  text.replace(text.find(kAddress), kAddress.size(),
               absl::StrCat(made, "\n  store ptr ", given, ", ptr %p\n",
                            "  %at = load ptr, ptr %p"));
  ASSERT_OK_AND_ASSIGN(Module module, ParseModule(text));
  const Function &function = module.functions.at("f");
  Places places(module);
  FunctionPlaces in_function(places, function);
  auto store = absl::c_find_if(function.blocks[0].instructions,
                               [](const Instruction &instruction) {
                                 return instruction.code == Code::kStore;
                               });
  const Value &address = store->operands.front();
  auto names = [&](const std::vector<size_t> &cells) {
    return absl::StrJoin(cells, ", ",
                         [&](std::string *absl_nonnull out, size_t cell) {
                           absl::StrAppend(out, places.names()[cell]);
                         });
  };
  EXPECT_EQ(names(in_function.ScalarsAt(address)), scalars);
  EXPECT_EQ(names(in_function.CellsFrom(address)), from);
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Places, GivenAddressTest,
    testing::Values(
        Given{"%word", "f %word", "f %word"},
        Given{"@pointers", "@pointers",
              "@pointers, @pointers, @pointers, @pointers"},
        // That of a struct is not that of its first member, but in a constant.
        Given{"%held", "",
              "struct.holds 0, struct.ops 1, struct.ops 2, struct.ops 2"},
        Given{"@pair", "struct.small 0", "struct.small 0"},
        // Of a member, by what names it and by the object.
        Given{"%at.1", "struct.ops 1", "struct.ops 1",
              "%at.1 = getelementptr %struct.ops, ptr %p, i64 0, i32 1"},
        Given{"%at.1", "struct.ops 2", "struct.ops 2, struct.ops 2",
              "%at.1 = getelementptr i8, ptr %held, i64 24"},
        // A struct in a struct.
        Given{"%at.1", "", "struct.ops 1, struct.ops 2, struct.ops 2",
              "%at.1 = getelementptr %struct.holds, ptr %p, i64 0, i32 1"},
        Given{"%p", "", ""}));

}  // namespace
}  // namespace bedrock
