// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof: crux cannot run RE2, which reads the module, as dcfs's proofs of
// its parsers have shown. Not tried again for this. A stand-in for RE2 would
// leave little to prove.
#include "bedrock/proof/stand_ins.h"

#include <string_view>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/strings/str_cat.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::Pair;

TEST(UseStandInsTest, EachUseIsOfTheStandIn) {
  constexpr std::string_view kModule = R"(%n = type { ptr, ptr }

@_ZN7bedrock10StandInForIXadL_Z1fiEEE6kNamesE = weak_odr constant %n { %a { [1 x ptr] [ptr @_Z1fi] }, ptr @"other f" }, align 8
@table = constant [2 x ptr] [ptr @_Z1fi, ptr @_Z1fii]

define i32 @"other f"(i32 %0) {
  ret i32 0
}

declare i32 @_Z1fi(i32)

define i32 @g(i32 %0) personality ptr @_Z1fi {
  %2 = call i32 @_Z1fi(i32 %0)
  %3 = call i32 @_Z1fii(i32 %2, ptr @_Z1fi)
  ret i32 %3
}
)";
  EXPECT_THAT(UseStandIns(kModule, MayBeUnused::kThoseOfTheCLibrary),
              IsOkAndHolds(R"(%n = type { ptr, ptr }

@table = constant [2 x ptr] [ptr @"other f", ptr @_Z1fii]

define i32 @"other f"(i32 %0) {
  ret i32 0
}

declare i32 @_Z1fi(i32)

define i32 @g(i32 %0) personality ptr @"other f" {
  %2 = call i32 @"other f"(i32 %0)
  %3 = call i32 @_Z1fii(i32 %2, ptr @"other f")
  ret i32 %3
}
)"));
}

TEST(StandInsInTest, EachHasItsSymbolWithoutQuotes) {
  EXPECT_THAT(
      StandInsIn("@_ZN7bedrock10StandInForIXadL_Z1fiEEE6kNamesE = constant %n "
                 "{ %a { [1 x ptr] [ptr @_Z1fi] }, ptr @\"other f\" }\n"),
      IsOkAndHolds(ElementsAre(Pair("_Z1fi", "other f"))));
}

// As clang writes the pointer to one.
TEST(StandInsInTest, AMemberHasOneUnlessItIsVirtual) {
  constexpr std::string_view kNames =
      "@_ZN7bedrock10StandInForIXadL_ZN1C1fEvEEE6kNamesE = constant %n "
      "{ %a { [1 x { i64, i64 }] [{ i64, i64 } { i64 ";
  EXPECT_THAT(
      StandInsIn(absl::StrCat(
          kNames, "ptrtoint (ptr @_ZN1C1fEv to i64), i64 0 }] }, ptr @g }\n")),
      IsOkAndHolds(ElementsAre(Pair("_ZN1C1fEv", "g"))));
  EXPECT_THAT(StandInsIn(absl::StrCat(kNames, "1, i64 0 }] }, ptr @g }\n")),
              StatusIs(absl::StatusCode::kInvalidArgument,
                       HasSubstr("1 StandInFor, of which 0")));
}

TEST(UseStandInsTest, OneOfTheCLibraryIsUnusedOnlyWhereThatIsAllowed) {
  constexpr std::string_view kModule =
      "@_ZN7bedrock10StandInForIXadL_Z1fiEEE6kNamesE = constant %n "
      "{ %a { [1 x ptr] [ptr @fsync] }, ptr @g }\n"
      "declare i32 @fsync(i32)\n";
  EXPECT_THAT(UseStandIns(kModule, MayBeUnused::kThoseOfTheCLibrary),
              IsOkAndHolds("declare i32 @fsync(i32)\n"));
  EXPECT_THAT(UseStandIns(kModule, MayBeUnused::kNone),
              StatusIs(absl::StatusCode::kInvalidArgument,
                       HasSubstr("does not use: @fsync")));
}

TEST(UseStandInsTest, OneOfWhatNothingUsesIsForAProofThatDoesNotNameIt) {
  constexpr std::string_view kModule =
      "@_ZN7bedrock10StandInForIXadL_Z1fiEEE6kNamesE = constant %n "
      "{ %a { [1 x ptr] [ptr @_Z1fi] }, ptr @g }\n"
      "declare i32 @_Z1fi(i32)\n";
  EXPECT_THAT(UseStandIns(kModule, MayBeUnused::kAny),
              IsOkAndHolds("declare i32 @_Z1fi(i32)\n"));
  EXPECT_THAT(UseStandIns(kModule, MayBeUnused::kThoseOfTheCLibrary),
              StatusIs(absl::StatusCode::kInvalidArgument,
                       HasSubstr("does not use: @_Z1fi")));
}

TEST(UseStandInsTest, NamesThatItCannotReadAreAnError) {
  constexpr std::string_view kModule =
      "@_ZN7bedrock10StandInForIXadL_Z1fiEEE6kNamesE = constant %n undef\n";
  EXPECT_THAT(UseStandIns(kModule, MayBeUnused::kAny),
              StatusIs(absl::StatusCode::kInvalidArgument,
                       HasSubstr("1 StandInFor, of which 0")));
  EXPECT_THAT(FunctionsWithStandIn(kModule),
              StatusIs(absl::StatusCode::kInvalidArgument));
  EXPECT_THAT(StandInsIn(kModule),
              StatusIs(absl::StatusCode::kInvalidArgument));
}

TEST(FunctionsWithStandInTest, AreNamedAsTheirSymbols) {
  EXPECT_THAT(FunctionsWithStandIn(
                  "@_ZN7bedrock10StandInForIXadL_Z1fiEEE6kNamesE = constant %n "
                  "{ %a { [1 x ptr] [ptr @_Z1fi] }, ptr @g }, align 8\n"),
              IsOkAndHolds(ElementsAre("_Z1fi")));
}

}  // namespace
}  // namespace bedrock
