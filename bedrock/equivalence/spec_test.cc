// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The reader of a specification. Of the lines that crux can read, for any
// letter or digit in them. No proof has the rest, which are tests on examples:
// their lines put a name into one of Abseil's maps, or read a number with a
// sign or of a member. A proof was tried of each kind (2026-12-28). crux stops
// in the map, where Abseil takes a pointer for a number.
#include "bedrock/equivalence/spec.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "absl/status/statusor.h"
#include "bedrock/proof/proved_test.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::Optional;
using ::testing::Pair;
using ::testing::UnorderedElementsAre;

// `any` is up to how far the last letter is from `first`.
char From(char first, uint32_t any) {
  return static_cast<char>(first + static_cast<char>(any));
}

// source: "field s 0 1:2" below, in which they are.
constexpr size_t kMember = 8;
// source: the same.
constexpr size_t kOld = 10;
// source: the same.
constexpr size_t kNew = 12;

uint64_t NumberOf(char digit) { return static_cast<uint64_t>(digit - '0'); }

PROVED_TEST(SpecTest, AnUnknownKindOfLineIsAnError) {
  constexpr size_t kFifth = 4;
  std::string line = "entry a";
  line[0] = From('e', Any32UpTo("first letter", 'z' - 'e'));
  line[2] = From('t', Any32UpTo("third letter", 'z' - 't'));
  line[kFifth] = From('y', Any32UpTo("fifth letter", 'z' - 'y'));
  bool is_entry = line == "entry a";
  absl::StatusOr<Spec> spec = ParseSpec(line);
  EXPECT_TRUE(spec.ok() == is_entry);
  if (is_entry) EXPECT_TRUE(spec->entries.size() == 1);
  SOMETIMES(is_entry);
  SOMETIMES(!is_entry);
}

PROVED_TEST(SpecTest, AFieldMayHaveAnyTwoValues) {
  std::string line = "field s 0 1:2";
  line[kMember] = From('0', Any32UpTo("member", '9' - '0'));
  line[kOld] = From('0', Any32UpTo("before", '9' - '0'));
  line[kNew] = From('0', Any32UpTo("now", '9' - '0'));
  absl::StatusOr<Spec> spec = ParseSpec(line);
  bool has_field = spec.ok() && spec->fields.size() == 1;
  EXPECT_TRUE(has_field);
  if (!has_field) return;
  const Field &field = spec->fields[0];
  EXPECT_TRUE(field.member == NumberOf(line[kMember]));
  EXPECT_TRUE(field.values.size() == 1);
  EXPECT_TRUE(field.values[0].first == NumberOf(line[kOld]));
  EXPECT_TRUE(field.values[0].second == NumberOf(line[kNew]));
  SOMETIMES(line[kOld] == line[kNew]);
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

TEST(ParseSpecTest, OnlyAPropertyTrusts) {
  ASSERT_OK_AND_ASSIGN(Spec spec, ParseSpec("trusted f p q\ntrusted g\n"));
  EXPECT_THAT(spec.trusted, ElementsAre(Pair("f", ElementsAre("p", "q")),
                                        Pair("g", ElementsAre())));
  EXPECT_THAT(TrustedOf(spec), ElementsAre("f", "g"));
  EXPECT_THAT(PredicatesOf(spec), ElementsAre("p", "q"));
  EXPECT_FALSE(ParseSpecOfTwo("entry f\ntrusted g\n").ok());
  EXPECT_FALSE(ParseSpecOfTwo("entry f\nnever g\n").ok());
}

TEST(ParseSpecTest, OnlyALoopOfAPropertyIsSaidToEnd) {
  ASSERT_OK_AND_ASSIGN(Spec spec, ParseSpec("ends f n one two\n"));
  EXPECT_THAT(spec.ending,
              ElementsAre(Pair(Pair("f", "one"), ElementsAre("n")),
                          Pair(Pair("f", "two"), ElementsAre("n"))));
  EXPECT_THAT(PredicatesOf(spec), ElementsAre("n", "n"));
  EXPECT_FALSE(ParseSpecOfTwo("entry f\nends f n one\n").ok());
}

TEST(RootsOfTest, AProofBeginsWithTheEntriesAndThePredicates) {
  constexpr std::string_view kLines =
      "requires f p\nholds g q entry\nfollows g r entry\n";
  ASSERT_OK_AND_ASSIGN(Spec spec, ParseSpec(kLines));
  EXPECT_THAT(PredicatesOf(spec), UnorderedElementsAre("p", "q", "r"));
  // Then each function is one.
  EXPECT_THAT(RootsOf(spec), IsEmpty());
  ASSERT_OK_AND_ASSIGN(
      spec, ParseSpec(std::string(kLines) +
                      "entry f\nentry h\nrenamed f k\nrenamed a b\n"));
  EXPECT_THAT(RootsOf(spec),
              UnorderedElementsAre("p", "q", "r", "f", "h", "k"));
}

class WrongLineTest : public testing::TestWithParam<std::string_view> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(WrongLineTest, IsAnError) { EXPECT_FALSE(ParseSpec(GetParam()).ok()); }

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    ParseSpecTest, WrongLineTest,
    testing::Values(
        "entry", "entry a b", "true a b", "asume f", "field struct.a",
        "field struct.a x", "field struct.a 1 5", "renamed a",
        "field struct.a 1 range 5", "inline f of g", "holds f p",
        "inline f of g h", "inline f g", "field struct.a 1 5:6 7:8 x",
        "field struct.a 1 unless x 3", "field struct.a 1 unless 0 x",
        "field struct.a 1 unless 0", "field struct.a 1 range 5 9",
        "field struct.a 1 range -5 -1", "field struct.a 1 range x 9",
        "field struct.a 1 range 0 x", "field struct.a 1 extent x",
        "field struct.a 1 extent 1 2", "field struct.a 1 between 5",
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
        "case f x 1", "case f 0 x", "case f 0 1 2", "requires f",
        "keeps_none f p", "never f p", "follows f p", "ends f p", "apart f",
        "changes_only f 0\nchanges_only f 1", "changes_only f p",
        "trusted f\nfield struct.a 1"));

}  // namespace
}  // namespace bedrock
