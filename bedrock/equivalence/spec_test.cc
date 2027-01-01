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
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "bedrock/proof/proved_test.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::testing::Contains;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::Key;
using ::testing::Optional;
using ::testing::Pair;
using ::testing::SizeIs;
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

TEST(ParseSpecTest, ARightSaysWhatHasNone) {
  ASSERT_OK_AND_ASSIGN(Spec spec,
                       ParseSpec("right a\nright b must\nright c none i32 -1\n"
                                 "right d must none i8 255\n"
                                 "right e none i32 -2147483648\n"
                                 "right f none i64 -1\n"));
  EXPECT_THAT(spec.must_use, ElementsAre("b", "d"));
  std::vector<std::pair<int, uint64_t>> none;
  for (const auto &[name, of] : spec.rights) {
    none.emplace_back(of.bits, of.value);
  }
  EXPECT_THAT(none, ElementsAre(Pair(0, 0), Pair(0, 0), Pair(32, 0xffffffff),
                                Pair(8, 255), Pair(32, 0x80000000),
                                Pair(64, UINT64_MAX)));
}

TEST(ParseSpecTest, OnlyAPropertyTrusts) {
  ASSERT_OK_AND_ASSIGN(Spec spec, ParseSpec("trusted f p q\ntrusted g\n"));
  EXPECT_THAT(spec.trusted, ElementsAre(Pair("f", ElementsAre("p", "q")),
                                        Pair("g", ElementsAre())));
  EXPECT_THAT(TrustedOf(spec), ElementsAre("f", "g"));
  EXPECT_THAT(PredicatesOf(spec), ElementsAre("p", "q"));
  EXPECT_FALSE(ParseSpecOfTwo("entry f\ntrusted g\n").ok());
  EXPECT_FALSE(ParseSpecOfTwo("entry f\nnever g\n").ok());
  EXPECT_FALSE(ParseSpecOfTwo("entry f\nfrom_entry f\n").ok());
  EXPECT_FALSE(ParseSpecOfTwo("entry f\nstand_in g\n").ok());
  EXPECT_FALSE(ParseSpecOfTwo("entry f\nassembly g\n").ok());
  EXPECT_FALSE(ParseSpec("true f\nassembly g h\n").ok());
  EXPECT_FALSE(ParseSpecOfTwo("entry f\nright g\n").ok());
}

// No proof: crux cannot run the ABI demangler. These examples include both
// declarations and definitions, whose symbols have to be read before parsing
// the proof's reachable bodies.
TEST(ParseSpecTest, CppNamesChooseOneFunction) {
  constexpr std::string_view kProgram = R"(
target triple = "x86_64-unknown-linux-gnu"
declare void @plain()
declare void @_Z()
declare void @_ZN4absl12lts_202608173FunENSt3__14viewE(ptr)
declare void @_ZN4absl12lts_2026081712_GLOBAL__N_13FunEi(i32)
declare void @_ZN3foo3BarIiEEvT_(i32)
declare void @_ZN3foo3TagB3barEv()
declare void @_ZN3foo3ObjE()
declare void @_Z3foov()
declare void @_ZNK2FnclEi(ptr, i32)
declare void @_ZNK2FnltEi(ptr, i32)
define void @"_ZN4absl12lts_202608173FunEi"(i32 %x) {
  ret void
}
; declare void @_ZN4absl12lts_202608173FunEc(i8)
declare void
)";
  constexpr std::string_view kView = "_ZN4absl12lts_202608173FunENSt3__14viewE";
  constexpr std::string_view kInt = "_ZN4absl12lts_202608173FunEi";
  ASSERT_OK_AND_ASSIGN(
      Spec spec, ParseSpec("trusted absl::Fun(std::view) absl::Fun(int)\n"
                           "requires absl::Fun(int) absl::Fun(std::view)\n"
                           "keeps_none absl::Fun(std::view)# comment\n"
                           "changes_only absl::Fun(std::view) 0\n"
                           "right absl::Fun(int)\n"
                           "makes free absl::Fun(std::view)\n"
                           "uses free absl::Fun(std::view) 0 or_none\n"
                           "takes_none absl::Fun(std::view) absl::Fun(int)\n"
                           "needs free absl::Fun(int) 0\n"
                           "passes free absl::Fun(int) 0 or_none unless "
                           "foo::Bar(...)\n"
                           "renamed absl::Fun(std::view) absl::Fun(int)\n"
                           "follows foo(...) foo::Tag loop\n"
                           "ends foo(...) plain loop\n"
                           "never \"absl::(anonymous namespace)::Fun(...)\"\n"
                           "never foo::Bar(...)\n"
                           "never \"llvm#probe\"# comment\n"
                           "never \"Fn::operator<(...)\"\n"
                           "never \"Fn::operator()(int) const\"",
                           kProgram));
  EXPECT_THAT(spec.trusted, Contains(Pair(kView, ElementsAre(kInt))));
  EXPECT_THAT(spec.required, ElementsAre(Pair(kInt, ElementsAre(kView))));
  EXPECT_THAT(spec.keeps_only, ElementsAre(Pair(kView, ElementsAre())));
  EXPECT_THAT(spec.changes_only,
              ElementsAre(Pair(kView, ElementsAre(Pair(0, std::nullopt)))));
  // The name of a right is no function.
  EXPECT_THAT(spec.rights, ElementsAre(Key("absl::Fun(int)")));
  EXPECT_THAT(spec.right_lines, UnorderedElementsAre(Pair(kView, SizeIs(3)),
                                                     Pair(kInt, SizeIs(2))));
  EXPECT_THAT(spec.old_names, ElementsAre(Pair(kInt, kView)));
  EXPECT_THAT(PredicatesOf(spec),
              UnorderedElementsAre(kInt, kView, "_ZN3foo3TagB3barEv", "plain",
                                   "_ZN3foo3BarIiEEvT_"));
  EXPECT_THAT(spec.never,
              UnorderedElementsAre("_ZN4absl12lts_2026081712_GLOBAL__N_13FunEi",
                                   "_ZN3foo3BarIiEEvT_", "_ZNK2FnclEi",
                                   "_ZNK2FnltEi", "llvm#probe"));
  EXPECT_EQ(
      ParseSpec("trusted Fn::operator(...)", kProgram).status().ToString(),
      "INVALID_ARGUMENT: no function Fn::operator(...)");
  EXPECT_THAT(ParseSpec("right free\nuses free", kProgram).status().ToString(),
              HasSubstr("an unknown line"));
  auto ambiguous = ParseSpec("never absl::Fun(...)", kProgram).status();
  EXPECT_EQ(ambiguous.code(), absl::StatusCode::kInvalidArgument);
  EXPECT_THAT(ambiguous.ToString(), HasSubstr("absl::Fun(std::view)"));
  EXPECT_THAT(ambiguous.ToString(), HasSubstr("absl::Fun(int)"));
  auto absent = ParseSpec("never absl::Fun(char)", kProgram).status();
  EXPECT_EQ(absent.ToString(), "INVALID_ARGUMENT: no function absl::Fun(char)");
  EXPECT_EQ(ParseSpec("never foo::Obj(...)", kProgram).status().ToString(),
            "INVALID_ARGUMENT: no function foo::Obj(...)");
  EXPECT_EQ(ParseSpec("trusted bedrock::F(...)",
                      "declare void @_ZZN7bedrock1FEiENKUlvE_clEv(ptr)")
                .status()
                .ToString(),
            "INVALID_ARGUMENT: no function bedrock::F(...)");
  EXPECT_EQ(
      ParseSpec("trusted ns::C(...)", "declare void @_ZN2ns1CIiEC2Ev(ptr)")
          .status()
          .ToString(),
      "INVALID_ARGUMENT: no function ns::C(...)");
  // A thunk is another function than the one that its name ends with.
  EXPECT_EQ(
      ParseSpec("trusted ns::C::f(...)", "declare void @_ZThn8_N2ns1C1fEv(ptr)")
          .status()
          .ToString(),
      "INVALID_ARGUMENT: no function ns::C::f(...)");
  ASSERT_OK_AND_ASSIGN(Spec whole,
                       ParseSpec("never ns::F(...)\nnever ns::C::f(...)",
                                 "declare void @_ZN2ns1FB3tagIiEEvv()\n"
                                 "declare void @_ZNK2ns1C1fEv.cold(ptr)\n"
                                 "declare void @_ZThn8_N2ns1C1fEv(ptr)"));
  EXPECT_THAT(whole.never, UnorderedElementsAre("_ZN2ns1FB3tagIiEEvv",
                                                "_ZNK2ns1C1fEv.cold"));
  EXPECT_EQ(ParseSpec("entry \"absl::Fun(int)", kProgram).status().ToString(),
            "INVALID_ARGUMENT: an unclosed quoted name");
  // An ABI tag names a version of a library, as an inline namespace does.
  ASSERT_OK_AND_ASSIGN(Spec tagged,
                       ParseSpec("never \"ns::C::end() const\"",
                                 "declare void @_ZNK2ns1C3endB3tagEv(ptr)"));
  EXPECT_THAT(tagged.never, ElementsAre("_ZNK2ns1C3endB3tagEv"));

  // A constructor has no address that C++ could name.
  ASSERT_OK_AND_ASSIGN(
      Spec of, ParseSpec("true ns::Claim(...)\nof ns::Claim(...) ns::C::C()",
                         "declare i1 @_ZN2ns5ClaimEv()\n"
                         "declare void @_ZN2ns1CC2Ev(ptr)"));
  EXPECT_THAT(of.of,
              ElementsAre(Pair("_ZN2ns5ClaimEv", ElementsAre("_ZN2ns1CC2Ev"))));
  // What llvm-link makes of two files with a private function `f` each.
  constexpr std::string_view kTwo =
      "define internal void @f() {\n  ret void\n}\n"
      "define internal void @f.3() {\n  ret void\n}\n"
      "define void @g() {\n  ret void\n}\n"
      "define internal void @g.cold() {\n  ret void\n}\n";
  EXPECT_THAT(ParseSpec("true claim\nof claim f", kTwo).status().ToString(),
              HasSubstr("`of claim f`: another private function had that name, "
                        "and is f.3 now"));
  ASSERT_OK_AND_ASSIGN(of, ParseSpec("true claim\nof claim g", kTwo));
  EXPECT_THAT(of.of, ElementsAre(Pair("claim", ElementsAre("g"))));

  ASSERT_OK_AND_ASSIGN(
      Spec pair,
      ParseSpecOfTwo(
          "entry absl::Fun(std::view)\n"
          "renamed absl::Fun(std::view) absl::Fun(std::view)\n"
          "inline absl::Fun(int) in absl::Fun(std::view)\n"
          "field struct.s 0",
          "declare void @_ZN4absl12lts_202507013FunENSt3__14viewE(ptr)",
          kProgram));
  constexpr std::string_view kOldView =
      "_ZN4absl12lts_202507013FunENSt3__14viewE";
  EXPECT_THAT(RootsOf(pair), ElementsAre(kOldView, kView));
  EXPECT_THAT(pair.inlined, ElementsAre(Pair(kInt, ElementsAre(kOldView))));
  ASSERT_OK_AND_ASSIGN(
      pair, ParseSpecOfTwo("entry absl::Fun(int)", std::nullopt, kProgram));
  EXPECT_THAT(pair.entries, ElementsAre(kInt));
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
  // No call leads to what stands in for assembly.
  ASSERT_OK_AND_ASSIGN(spec, ParseSpec("true f\nassembly t\n"));
  EXPECT_THAT(RootsOf(spec),
              ElementsAre("f", "bedrock_assembly_t", "bedrock_stand_in_t"));
}

class WrongLineTest : public testing::TestWithParam<std::string_view> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(WrongLineTest, IsAnError) {
  EXPECT_FALSE(ParseSpec(GetParam()).ok());
  EXPECT_FALSE(ParseSpec(GetParam(), "").ok());
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    ParseSpecTest, WrongLineTest,
    testing::Values(
        "follows f",  // No third word for a C++ name to be in.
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
        "keeps_none f p", "keeps_none f 0", "keeps_only f", "keeps_only f p",
        "keeps_none f\nkeeps_only f 0", "stand_in f p", "stand_in f p q",
        "stand_in f of", "from_entry f p", "never f p", "true f\nof f",
        "true f\nof f g h", "follows f p", "ends f p", "apart f",
        "changes_only f 0\nchanges_only f 1", "changes_only f p",
        "changes_only f 0 0:8", "changes_only f 0:", "changes_only f 0:0",
        "changes_only f 0:p", "changes_only f p:8", "keeps_only f 0:8",
        "changes_only f", "changes_nothing f 0",
        "changes_nothing f\nchanges_only f 0", "trusted f\nfield struct.a 1",
        "stand_in f\nfield struct.a 1"));

TEST(SpecTest, WhatIsOwedIsNotTrusted) {
  ASSERT_OK_AND_ASSIGN(Spec spec, ParseSpec("owed f p\nowed f q"));
  EXPECT_THAT(spec.owed, ElementsAre("f"));
  EXPECT_THAT(spec.trusted, ElementsAre(Pair("f", ElementsAre("p", "q"))));
  for (std::string_view text :
       {"frees_none f p", "owed f p\ntrusted f", "trusted f\nowed f p"}) {
    EXPECT_FALSE(ParseSpec(text).ok()) << text;
  }
}

// A handler that `new` calls may free anything.
TEST(SpecTest, NothingFreesNoneWhereNewHasAHandler) {
  constexpr std::string_view kFreesNone = "trusted _Znwm\nfrees_none _Znwm";
  constexpr std::string_view kSetsIt =
      "declare ptr @_Znwm(i64)\n"
      "declare ptr @_ZSt15set_new_handlerPFvvE(ptr)\n";
  EXPECT_TRUE(ParseSpec("trusted _Znwm", kSetsIt).ok());
  ASSERT_OK_AND_ASSIGN(Spec of_new,
                       ParseSpec(kFreesNone, "declare ptr @_Znwm(i64)\n"));
  EXPECT_THAT(of_new.frees_none, ElementsAre("_Znwm"));
  absl::StatusOr<Spec> spec = ParseSpec(kFreesNone, kSetsIt);
  EXPECT_THAT(spec.status().ToString(),
              HasSubstr("calls std::set_new_handler"));
}

}  // namespace
}  // namespace bedrock
