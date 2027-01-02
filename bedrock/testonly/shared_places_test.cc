// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// How what is shared is named, and held to the list. No proof tried: most of it
// is what other programs print. //bedrock:shared_memory_test names what a real
// program shares.
#include "bedrock/testonly/shared_places.h"

#include <cstdint>
#include <string>
#include <string_view>

#include "absl/container/btree_map.h"
#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/strings/str_cat.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/case_name.h"
#include "bedrock/testonly/debug_types.h"
#include "bedrock/testonly/shared_trace.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;
using ::testing::_;
using ::testing::AllOf;
using ::testing::ElementsAre;
using ::testing::Field;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::Pair;

TEST(SharedPlacesTest, NamesMemoryWithoutATypeByWhoGotIt) {
  constexpr uint64_t kUse = 0x100;
  constexpr uint64_t kRead = 0x200;
  constexpr uint64_t kWrap = 0x300;
  constexpr uint64_t kGot = 0x400;
  constexpr uint64_t kInThirdWord = 17;
  constexpr uint64_t kLock = 0x9009;
  constexpr uint64_t kId = 0xa000;
  SourcePlaces code = ParseSourcePlaces(
      "0x100\nstd::swap(int&)\n/proc/self/cwd/x/include/c++/v1/"
      "swap.h:1:1\np::Use(int)\n"
      "/proc/self/cwd/p/use.cc:7:3\n\n0x200\np::Read()\np/read.cc:8:1\n\n"
      "0x300\nGiven(void*)\nw.cc:1:1\n__wrap_malloc\nw.cc:2:"
      "1\n\n0x400\nsqlite3MemMalloc\nsqlite.c:3:2\n_ZN1aE\na.cc:1:"
      "1\ndecltype(auto) p::Apply(int)\na.cc:2:1\npcacheAlloc\n"
      "sqlite.c:9:2\n\n");
  SharedBytes shared = {
      .blocks = {{.stack = {kWrap, kGot}}},
      .bytes = {{.block = 0,
                 .offset = kInThirdWord,
                 .first = {.places = {kUse}, .is_written = true},
                 .second = {.places = {kRead}, .is_read = true}},
                // Another of the same word.
                {.block = 0,
                 .offset = kInThirdWord + 1,
                 .first = {.places = {kUse}, .is_read = true},
                 .second = {.places = {kRead}, .is_read = true}},
                {.is_mallocs = true,
                 .first = {.places = {kRead}},
                 .second = {.places = {kRead}}},
                {.offset = kLock,
                 .first = {.places = {kRead}},
                 .second = {.places = {kRead}}},
                {.offset = kId,
                 .first = {.places = {kRead}},
                 .second = {.places = {kRead}}}}};
  ASSERT_OK_AND_ASSIGN(
      auto variables,
      ParseVariables("0x9009\nunixBigLock\n36864 40\nsqlite.c:3\n\n"
                     "0xa000\nabsl::lts_20260817::g_id\n40960 8\nid.cc:4\n\n"));
  auto by_read = Field(&PlaceUse::place, "p::Read at p/read.cc:8:1");
  auto read = AllOf(Field(&SharedPlace::first, by_read),
                    Field(&SharedPlace::second, by_read));
  EXPECT_THAT(PlacesOf(shared, code, variables, DebugTypes("")),
              IsOkAndHolds(ElementsAre(
                  Pair("absl::g_id+0", read), Pair("malloc", read),
                  Pair("memory of pcacheAlloc+16",
                       AllOf(Field(&SharedPlace::first,
                                   PlaceUse{.place = "p::Use at p/use.cc:7:3",
                                            .is_read = true,
                                            .is_written = true}),
                             Field(&SharedPlace::second,
                                   PlaceUse{.place = "p::Read at p/read.cc:8:1",
                                            .is_read = true}))),
                  Pair("unixBigLock+8", read))));
}

// A table of Abseil's and a block of an array, of which one byte is shared.
struct OneByte {
  std::string_view name;
  // The function that got the block.
  std::string_view function;
  uint64_t size;
  uint64_t offset;
  std::string_view owner;
};
class OneByteTest : public ::testing::TestWithParam<OneByte> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(OneByteTest, HasTheNameOfWhatIsThere) {
  constexpr uint64_t kUse = 0x100;
  constexpr uint64_t kGot = 0x200;
  DebugTypes types(R"(
0x0000000b: DW_TAG_base_type
              DW_AT_name	("long")
              DW_AT_byte_size	(0x08)
0x00000010: DW_TAG_structure_type
              DW_AT_name	("Triple")
              DW_AT_byte_size	(0x18)
0x00000011:   DW_TAG_member
                DW_AT_name	("a")
                DW_AT_type	(0x0000000b "long")
                DW_AT_data_member_location	(0x00)
0x00000012:   DW_TAG_member
                DW_AT_name	("b")
                DW_AT_type	(0x0000000b "long")
                DW_AT_data_member_location	(0x08)
0x00000013:   DW_TAG_member
                DW_AT_name	("c")
                DW_AT_type	(0x0000000b "long")
                DW_AT_data_member_location	(0x10)
0x00000020: DW_TAG_structure_type
              DW_AT_name	("Owner")
              DW_AT_byte_size	(0x08)
0x00000021:   DW_TAG_member
                DW_AT_name	("table")
                DW_AT_type	(0x00000030 "absl::raw_hash_set<...>")
                DW_AT_data_member_location	(0x00)
0x0000002f: DW_TAG_namespace
              DW_AT_name	("absl")
0x00000030:   DW_TAG_class_type
                DW_AT_name	("raw_hash_set<absl::FlatHashSetPolicy<Triple> >")
                DW_AT_byte_size	(0x08)
)");
  SourcePlaces code = ParseSourcePlaces(absl::StrCat(
      "0x100\nUse()\nuse.cc:1:1\n\n0x200\n", GetParam().function, "\nx.h:3:1\n",
      GetParam().function.ends_with("main") ? ""
                                            : "Owner::Add()\nowner.cc:2:1\n",
      "\n"));
  SharedBytes shared = {.blocks = {{.size = GetParam().size, .stack = {kGot}}},
                        .bytes = {{.block = 0,
                                   .offset = GetParam().offset,
                                   .first = {.places = {kUse}},
                                   .second = {.places = {kUse}}}}};
  EXPECT_THAT(PlacesOf(shared, code, {}, types),
              IsOkAndHolds(ElementsAre(Pair(GetParam().owner, _))));
}

constexpr std::string_view kInTable = "absl::AllocateBackingArray<8>(void*)";
constexpr std::string_view kInArray =
    "std::__1::unique_ptr<Triple []> std::__1::make_unique<Triple []>(long)";
// 8 bytes, 23 of control, one that fills up, and 7 slots.
constexpr uint64_t kTable = 200;
// The same with 2 slots left out.
constexpr uint64_t kFewerSlots = 152;
// The number of them, and 2.
constexpr uint64_t kArray = 56;
constexpr uint64_t kSlots = 32;
constexpr uint64_t kNumber = 8;
// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    All, OneByteTest,
    ::testing::Values(
        OneByte{"control", kInTable, kTable, kSlots - 1,
                "control bytes of the table of Triple"},
        OneByte{"slot", kInTable, kTable, kSlots, "table of Triple.a"},
        OneByte{"fewer_slots", kInTable, kFewerSlots, kSlots,
                "table of Triple.a"},
        OneByte{"one_slot", kInTable, sizeof(uint64_t) * 3, 0,
                "table of Triple.a"},
        // Another function asked for the pointers in it, which is no name.
        OneByte{"table_of_no_class",
                "absl::AllocateBackingArray<8>(void*)\nx.h:1:1\n"
                "std::__1::allocator<Triple>::allocate(long)\nx.h:2:1\nmain",
                kTable, kSlots, "memory of main+32"},
        OneByte{"number", kInArray, kArray, kNumber - 1, "number of Triple[]"},
        OneByte{"element", kInArray, kArray, kNumber, "Triple.a"},
        OneByte{"fixture",
                "testing::internal::TestFactoryImpl<Triple>::CreateTest()",
                sizeof(uint64_t) * 3, sizeof(uint64_t), "Triple.b"}),
    CaseName());

TEST(SharedPlacesTest, RefusesWhatNobodyOwns) {
  constexpr uint64_t kUse = 0x100;
  constexpr uint64_t kStack = 0x7000;
  ASSERT_OK_AND_ASSIGN(auto variables,
                       ParseVariables("0x7000\n??\n0 0\n??:0\n\n"));
  EXPECT_THAT(PlacesOf({.blocks = {},
                        .bytes = {{.offset = kStack,
                                   .first = {.places = {kUse}},
                                   .second = {.places = {kUse}}}}},
                       ParseSourcePlaces("0x100\np::Use()\np/use.cc:7:3\n\n"),
                       variables, DebugTypes("")),
              StatusIs(absl::StatusCode::kInternal,
                       AllOf(HasSubstr("7000"), HasSubstr("p/use.cc:7:3"))));
}

TEST(SharedPlacesTest, RefusesAnAnswerWithoutAVariable) {
  EXPECT_THAT(ParseVariables("0x9008\n\n"),
              StatusIs(absl::StatusCode::kInternal, HasSubstr("9008")));
}

TEST(SharedPlacesTest, SaysTheOrderOfWhatIsSharedInOne) {
  SharedPlaces first = {
      {"A.b",
       {.first = {.place = "1", .is_written = true},
        .second = {.place = "2", .is_read = true, .is_written = true}}},
      {"A.c", {}}};
  SharedPlaces second = {{"A.b", {}}, {"A.d", {}}};
  EXPECT_THAT(RowsOf("x+y", first, second),
              ElementsAre(Pair("x+y A.b",
                               "  the first writes: 1\n"
                               "  the second reads and writes: 2"),
                          Pair("x+y A.c (if the first is before)", _),
                          Pair("x+y A.d (if the second is before)", _)));
}

TEST(SharedPlacesTest, FailsForARowMoreAndForOneLess) {
  absl::btree_map<std::string, std::string> rows = {{"x+y A.b", "used at 1"},
                                                    {"x+y A.c", "used at 2"}};
  EXPECT_THAT(
      CompareSharedList(ParseSharedList(RenderSharedList("", rows)), rows),
      IsEmpty());
  EXPECT_THAT(
      CompareSharedList(ParseSharedList("# x\nx+y A.b\nx+y A.d\n"), rows),
      ElementsAre("not in the list: x+y A.c\nused at 2",
                  "no longer shared: x+y A.d"));
}

TEST(SharedPlacesTest, LetsARowWithoutAWordStandForEachWord) {
  absl::btree_map<std::string, std::string> rows = {
      {"x+y A.b", "1"},
      {"x+y memory of Get+16", "2"},
      {"x+y memory of Get+8 (if the first is before)", "3"},
      {"x+y memory of GetMore+8", "4"},
      {"y+y memory of Get+8", "5"}};
  constexpr std::string_view kList =
      "# One.\n"
      "x+y memory of Get\n"
      "x+y memory of Get+16\n"
      "x+y memory of Gone\n"
      "\n"
      "# A type has members, and no words.\n"
      "x+y A\n";
  EXPECT_THAT(CompareSharedList(ParseSharedList(kList), rows),
              ElementsAre("not in the list: x+y A.b\n1",
                          "not in the list: x+y memory of GetMore+8\n4",
                          "not in the list: y+y memory of Get+8\n5",
                          "no longer shared: x+y A",
                          "no longer shared: x+y memory of Gone",
                          "in the list twice, as that without a word is: "
                          "x+y memory of Get+16"));
  EXPECT_EQ(RenderSharedList(kList, rows),
            "# One.\n"
            "x+y memory of Get\n"
            "\n"
            "# A type has members, and no words.\n"
            "x+y A.b\n"
            "x+y memory of GetMore+8\n"
            "y+y memory of Get+8\n");
}

}  // namespace
}  // namespace bedrock
