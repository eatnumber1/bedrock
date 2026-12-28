// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The reader of a specification. Of the lines that crux can read, for any
// letter or digit in them. No proof has the rest, which are tests on examples:
// their lines put a name into one of Abseil's maps, or read a number with a
// sign or of a member. A proof was tried of each kind (2026-12-28). crux stops
// in the map, where Abseil takes a pointer for a number.
#include "bedrock/equivalence/spec.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "absl/base/nullability.h"
#include "absl/status/statusor.h"
#include "bedrock/proof/proved_test.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock::equivalence {
namespace {

using ::testing::ElementsAre;
using ::testing::Optional;
using ::testing::Pair;

char AnyOf(const char *absl_nonnull name, char first, char last) {
  auto count = static_cast<uint32_t>(last - first);
  return static_cast<char>(first + static_cast<char>(Any32UpTo(name, count)));
}

uint64_t NumberOf(char digit) { return static_cast<uint64_t>(digit - '0'); }

PROVED_TEST(SpecTest, AnUnknownKindOfLineIsAnError) {
  std::string line = "entry a";
  line[0] = AnyOf("first letter", 'e', 'z');
  line[2] = AnyOf("third letter", 't', 'z');
  line[4] = AnyOf("fifth letter", 'y', 'z');
  bool is_entry = line == "entry a";
  absl::StatusOr<Spec> spec = ParseSpec(line);
  EXPECT_TRUE(spec.ok() == is_entry);
  if (is_entry) EXPECT_TRUE(spec->entries.size() == 1);
  SOMETIMES(is_entry);
  SOMETIMES(!is_entry);
}

PROVED_TEST(SpecTest, AFieldMayHaveAnyTwoValues) {
  std::string line = "field s 0 1:2";
  line[8] = AnyOf("member", '0', '9');
  line[10] = AnyOf("before", '0', '9');
  line[12] = AnyOf("now", '0', '9');
  absl::StatusOr<Spec> spec = ParseSpec(line);
  EXPECT_TRUE(spec.ok() && spec->fields.size() == 1);
  if (!spec.ok()) return;
  const Field &field = spec->fields[0];
  EXPECT_TRUE(field.member == NumberOf(line[8]));
  EXPECT_TRUE(field.values.size() == 1);
  EXPECT_TRUE(field.values[0].first == NumberOf(line[10]));
  EXPECT_TRUE(field.values[0].second == NumberOf(line[12]));
  SOMETIMES(line[10] == line[12]);
}

TEST(ParseSpecTest, ReadsEachKindOfField) {
  ASSERT_OK_AND_ASSIGN(Spec spec, ParseSpec("field struct.a 1 5:6 7:8\n"
                                            "field struct.a 2 unless 1 3 4\n"
                                            "field struct.a 3 range -1 9\n"
                                            "field struct.a 4 extent 100\n"));
  ASSERT_EQ(spec.fields.size(), 4);
  EXPECT_THAT(spec.fields[0].values, ElementsAre(Pair(5, 6), Pair(7, 8)));
  EXPECT_THAT(spec.fields[1].guard, Optional(1));
  EXPECT_THAT(spec.fields[1].guard_values, ElementsAre(3, 4));
  EXPECT_THAT(spec.fields[2].range, Optional(Pair(-1, 9)));
  EXPECT_THAT(spec.fields[3].extent, Optional(100));
}

TEST(ParseSpecTest, AFunctionMayBeInlinedInSomeOnly) {
  ASSERT_OK_AND_ASSIGN(Spec spec, ParseSpec("inline f\ninline g in h i\n"));
  EXPECT_THAT(spec.inlined, ElementsAre(Pair("f", ElementsAre()),
                                        Pair("g", ElementsAre("h", "i"))));
}

TEST(ParseSpecTest, ADifferenceMayBeInOneStructOnly) {
  ASSERT_OK_AND_ASSIGN(Spec spec,
                       ParseSpec("differs f struct.a 1\n"
                                 "differs f struct.a 2 same_in 3\n"));
  EXPECT_EQ(spec.differences.at("f")[0].same_in, std::nullopt);
  EXPECT_THAT(spec.differences.at("f")[1].same_in, Optional(3));
}

TEST(ParseSpecTest, ACaseGivesValuesAndNamesVariables) {
  ASSERT_OK_AND_ASSIGN(Spec spec, ParseSpec("case f 0 7 1 8 each i j\n"
                                            "case f 0 9\n"));
  EXPECT_THAT(spec.cases.at("f")[0].values,
              ElementsAre(Pair(0, 7), Pair(1, 8)));
  EXPECT_THAT(spec.cases.at("f")[0].each, ElementsAre("i", "j"));
  EXPECT_THAT(spec.cases.at("f")[1].values, ElementsAre(Pair(0, 9)));
}

TEST(ParseSpecTest, NumbersMayBeNegative) {
  ASSERT_OK_AND_ASSIGN(Spec spec,
                       ParseSpec("differs f struct.a 1 same_in 0 unless -2\n"));
  EXPECT_THAT(spec.differences.at("f")[0].except_results,
              ElementsAre(static_cast<uint64_t>(int64_t{-2})));
}

class WrongLineTest : public testing::TestWithParam<std::string_view> {};

TEST_P(WrongLineTest, IsAnError) { EXPECT_FALSE(ParseSpec(GetParam()).ok()); }

INSTANTIATE_TEST_SUITE_P(
    ParseSpecTest, WrongLineTest,
    testing::Values(
        "entry", "entry a b", "asume f", "field struct.a", "field struct.a x",
        "field struct.a 1 5", "renamed a", "field struct.a 1 range 5",
        "inline f of g", "holds f p", "inline f of g h", "inline f g",
        "field struct.a 1 5:6 7:8 x", "field struct.a 1 unless x 3",
        "field struct.a 1 unless 0 x", "field struct.a 1 unless 0",
        "field struct.a 1 range 5 9", "field struct.a 1 range -5 -1",
        "field struct.a 1 range x 9", "field struct.a 1 range 0 x",
        "field struct.a 1 extent x", "field struct.a 1 between 5",
        "field struct.a 1 x:5", "field struct.a 1 5:x", "new_member struct.a",
        "new_member struct.a x", "differs f struct.a", "differs f struct.a x",
        "differs f struct.a 1 same_in", "differs f struct.a 1 only_in 0",
        "differs f struct.a 1 same_in x",
        "differs f struct.a 1 same_in 0 unless",
        "differs f struct.a 1 same_in 0 if 1",
        "differs f struct.a 1 only_in 0 unless 1",
        "differs f struct.a 1 same_in 0 unless x", "allocator struct.a",
        "allocator struct.a x 1", "releaser struct.a", "releaser struct.a x",
        "allocator struct.a 1", "allocator struct.a 1 x", "case f 0",
        "case f x 1", "case f 0 x", "case f 0 1 2", "requires f", "follows f p",
        "apart f"));

}  // namespace
}  // namespace bedrock::equivalence
