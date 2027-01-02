// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof tried: the debug information is clang's.
#include "bedrock/testonly/debug_types.h"

#include <cstdint>
#include <optional>
#include <string_view>

#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::testing::Eq;
using ::testing::Optional;

// What llvm-dwarfdump prints of this, cut to what is read:
//
//   namespace p {
//   struct Part { long lock; int count; };
//   struct Base { long first; };
//   struct Table { absl::raw_hash_set<FlatHashMapPolicy<int, Part>> slots; };
//   struct Whole : Base { static int many; std::array<Part, 2> parts; };
//   }
constexpr std::string_view kDump = R"(
0x0000000b: DW_TAG_compile_unit
              DW_AT_name	("whole.cc")
0x00000010:   DW_TAG_base_type
                DW_AT_name	("long")
                DW_AT_byte_size	(0x08)
0x00000011:   DW_TAG_base_type
                DW_AT_name	("int")
                DW_AT_byte_size	(0x04)
0x00000020:   DW_TAG_namespace
                DW_AT_name	("p")
0x00000021:     DW_TAG_structure_type
                  DW_AT_name	("Part")
                  DW_AT_byte_size	(0x10)
0x00000022:       DW_TAG_member
                    DW_AT_name	("lock")
                    DW_AT_type	(0x00000010 "long")
                    DW_AT_data_member_location	(0x00)
0x00000023:       DW_TAG_member
                    DW_AT_name	("count")
                    DW_AT_type	(0x00000024 "const int")
                    DW_AT_data_member_location	(0x08)
0x00000024:     DW_TAG_const_type
                  DW_AT_type	(0x00000011 "int")
0x00000025:     DW_TAG_structure_type
                  DW_AT_name	("Base")
                  DW_AT_byte_size	(0x08)
0x00000026:       DW_TAG_member
                    DW_AT_name	("first")
                    DW_AT_type	(0x00000010 "long")
                    DW_AT_data_member_location	(0x00)
0x00000027:     DW_TAG_structure_type
                  DW_AT_name	("Whole")
                  DW_AT_byte_size	(0x28)
0x00000028:       DW_TAG_inheritance
                    DW_AT_type	(0x00000025 "p::Base")
                    DW_AT_data_member_location	(0x00)
0x00000029:       DW_TAG_member
                    DW_AT_name	("many")
                    DW_AT_type	(0x00000011 "int")
                    DW_AT_external	(true)
                    DW_AT_declaration	(true)
0x0000002a:       DW_TAG_member
                    DW_AT_name	("parts")
                    DW_AT_type	(0x00000041 "std::array<p::Part, 2UL>")
                    DW_AT_data_member_location	(0x08)
0x0000002b:       DW_TAG_subprogram
                    DW_AT_name	("Whole")
0x0000002c:         DW_TAG_structure_type
                      DW_AT_name	("Local")
0x0000002d:     DW_TAG_structure_type
                  DW_AT_name	("Table")
                  DW_AT_byte_size	(0x08)
0x0000002e:       DW_TAG_member
                    DW_AT_name	("slots")
                    DW_AT_type	(0x00000051 "absl::raw_hash_set<...>")
                    DW_AT_data_member_location	(0x00)
0x0000002f:     NULL
0x00000040:   DW_TAG_namespace
                DW_AT_name	("std")
0x00000041:     DW_TAG_structure_type
                  DW_AT_name	("array<p::Part, 2UL>")
                  DW_AT_byte_size	(0x20)
0x00000042:       DW_TAG_member
                    DW_AT_name	("elems")
                    DW_AT_type	(0x00000043 "p::Part[2]")
                    DW_AT_data_member_location	(0x00)
0x00000043:     DW_TAG_array_type
                  DW_AT_type	(0x00000021 "p::Part")
0x00000044:       DW_TAG_subrange_type
                    DW_AT_count	(0x02)
0x00000050:   DW_TAG_namespace
                DW_AT_name	("absl")
0x00000051:     DW_TAG_class_type
                  DW_AT_name	("raw_hash_set<absl::FlatHashMapPolicy<int, p::Part> >")
                  DW_AT_byte_size	(0x08)
0x00000052:     DW_TAG_union_type
                  DW_AT_name	("map_slot_type<int, p::Part>")
                  DW_AT_byte_size	(0x18)
0x00000053:       DW_TAG_member
                    DW_AT_name	("key")
                    DW_AT_type	(0x00000011 "int")
                    DW_AT_data_member_location	(0x00)
0x00000054:       DW_TAG_member
                    DW_AT_name	("value")
                    DW_AT_type	(0x00000041 "std::array<p::Part, 2UL>")
                    DW_AT_data_member_location	(0x00)
0x00000055:     DW_TAG_class_type
                  DW_AT_name	("Cord")
                  DW_AT_byte_size	(0x08)
0x00000056:       DW_TAG_member
                    DW_AT_name	("size")
                    DW_AT_type	(0x00000010 "long")
                    DW_AT_data_member_location	(0x00)
)";

TEST(DebugTypesTest, KnowsTheSizeOfATypeAndTheMemberOfAByte) {
  DebugTypes types(kDump);
  constexpr uint64_t kPart = 16;
  EXPECT_THAT(types.SizeOfType("p::Part"), Optional(Eq(kPart)));
  EXPECT_THAT(types.SizeOfType("p::Other"), Eq(std::nullopt));
  // The second element's: what std::array calls its member isn't said.
  EXPECT_THAT(types.MemberAt("p::Whole", 8 + 16 + 8),
              Optional(Eq(".parts[].count")));
  EXPECT_THAT(types.MemberAt("p::Whole", 0), Optional(Eq(".first")));
  // In the second of two that are side by side.
  EXPECT_THAT(types.MemberAt("p::Part", 16), Optional(Eq(".lock")));
  // Nothing but padding.
  EXPECT_THAT(types.MemberAt("p::Part", 12), Optional(Eq("")));
  // As a demangled function has it, and the largest of a union.
  EXPECT_THAT(types.MemberAt("absl::map_slot_type<int, p::Part>", 8),
              Optional(Eq("[].count")));
  EXPECT_THAT(types.MemberAt("std::array<p::Part, 2ul>", 0),
              Optional(Eq("[].lock")));
  // With nothing of the program's in it.
  EXPECT_THAT(types.MemberAt("absl::Cord", 0), Optional(Eq(".size")));
  EXPECT_THAT(types.MemberAt("p::Other", 0), Eq(std::nullopt));
}

TEST(DebugTypesTest, FindsTheTableOfAClass) {
  DebugTypes types(kDump);
  EXPECT_THAT(types.TableSlotOf("p::Table"),
              Optional(Eq("absl::map_slot_type<int, p::Part>")));
  EXPECT_THAT(types.TableSlotOf("p::Whole"), Eq(std::nullopt));
}

TEST(DebugTypesTest, ReadsTheNamesOfFunctions) {
  EXPECT_EQ(FirstTemplateArgument("A<int, B(C)>, D>::Get"), "A<int, B(C)>");
  EXPECT_EQ(FunctionName("int (anonymous namespace)::A<void (int)>::Get[abi:x1]"
                         "(long) const"),
            "int (anonymous namespace)::A<void (int)>::Get");
  EXPECT_EQ(ScopeOf("p::A<p::B>::Get<p::C>"), "p::A<p::B>");
  EXPECT_EQ(ScopeOf("main"), "");
}

}  // namespace
}  // namespace bedrock
