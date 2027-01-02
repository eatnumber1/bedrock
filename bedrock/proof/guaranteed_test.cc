// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, none tried: it is of what a proof's check refuses, and gtest's run
// of the same check shows it. //bedrock:poll_timeout_guarantees_test has the
// runs of crux.
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/functional/function_ref.h"
#include "absl/status/statusor.h"
#include "bedrock/guarantee.h"
#include "bedrock/proof/crucible.h"
#include "bedrock/proof/guaranteed.h"
#include "bedrock/proof/proved_test.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "gmock/gmock.h"
#include "gtest/gtest-spi.h"
#include "gtest/gtest.h"

// A proof has no body of bedrock_has_object. What these tests give is there.
// NOLINTNEXTLINE(misc-use-internal-linkage): guaranteed.h calls it.
bool IsAlwaysThere(const void *absl_nullable place,
                   size_t size) asm("bedrock_has_object");
bool IsAlwaysThere(const void *absl_nullable /*place*/, size_t /*size*/) {
  return true;
}
// The same of bedrock_is_set, but for one byte.
constexpr std::byte kUnset{};
// NOLINTNEXTLINE(misc-use-internal-linkage): guaranteed.h calls it.
bool IsSetHere(const void *absl_nullable place,
               size_t size) asm("bedrock_is_set");
bool IsSetHere(const void *absl_nullable place, size_t /*size*/) {
  return place != &kUnset;
}

namespace bedrock {

namespace {
absl::StatusOr<int> FailsWithErrno() { return ErrnoToStatus(EIO, "to read"); }
int NumberOf(const absl::StatusOr<int> &value) {
  return value.ok() ? *value : 0;
}
}  // namespace

// crux's: here a stand-in may give any answer, and writes one byte for all.
void CrucibleAssume(uint8_t /*condition*/, const void *absl_nonnull /*file*/,
                    int /*line*/) {}
constexpr char kAnyByte = '?';
void CrucibleHavocMemory(void *absl_nonnull memory, size_t length) {
  std::ranges::fill(SpanOf(static_cast<char *>(memory), length), kAnyByte);
}

template <>
struct Guarantee<&FailsWithErrno> {
  static bool Allows(const absl::StatusOr<int> &answer) { return !answer.ok(); }
};

template <>
struct Guarantee<&NumberOf> {
  static bool Allows(const absl::StatusOr<int> &value, int answer) {
    return answer == (value.ok() ? *value : 0);
  }
};

namespace {

// A buffer, and what a function does to it beside what it says.
constexpr size_t kSize = 4;
struct Given {
  std::array<char, kSize> bytes = {1, 2, 'c', 'd'};
  size_t written = 2;  // of the first
  size_t more = 0;     // of the answer
};
std::optional<size_t> WritesFirst(Given &given, size_t room) {
  std::fill_n(given.bytes.begin(), given.written, '\0');
  if (room == 0) return std::nullopt;
  return given.written + given.more;
}

// An answer that a stand-in gives, one that it doesn't, and one that nothing
// set.
enum class Said : uint8_t { kGiven, kNotGiven, kNotSet };
std::optional<Said> Says(Said said) { return said; }

}  // namespace

template <>
struct AnyOf<Said> {
  static bool CanMake(Said said) { return said != Said::kNotGiven; }
  static bool IsSet(Said said) { return said != Said::kNotSet; }
};
template <>
struct Guarantee<&Says> {
  static bool Allows(Said said, std::optional<Said> answer) {
    return answer == said;
  }
};

// It writes 2 bytes, and returns how many there were that were not 0.
template <>
struct Guarantee<&WritesFirst> {
  static bool Requires(const Given &given, size_t room) {
    return room <= given.bytes.size();
  }
  static std::array<Bytes, 1> Changes(Given &given, size_t /*room*/) {
    return {{{.first = given.bytes.data(), .size = 2}}};
  }
  static size_t Before(const Given &given, size_t /*room*/) {
    return static_cast<size_t>(given.bytes[1]);
  }
  static bool Allows(const Given &given, size_t room,
                     std::optional<size_t> answer, size_t before) {
    if (room == 0) return !answer.has_value();
    return answer == before && given.bytes[1] == 0;
  }
};

namespace {

using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;

// The messages of the checks that fail in `run`.
std::vector<std::string> FailuresOf(absl::FunctionRef<void()> run) {
  testing::TestPartResultArray failures;
  {
    testing::ScopedFakeTestPartResultReporter reporter(
        testing::ScopedFakeTestPartResultReporter::
            INTERCEPT_ONLY_CURRENT_THREAD,
        &failures);
    run();
  }
  std::vector<std::string> messages;
  messages.reserve(static_cast<size_t>(failures.size()));
  for (int i = 0; i < failures.size(); ++i) {
    messages.emplace_back(failures.GetTestPartResult(i).message());
  }
  return messages;
}

void ExpectKept() {
  bool is_kept = Guaranteed<&FailsWithErrno>::Keeps();
  EXPECT_TRUE(is_kept);
}

// Its callers' proofs would hold without that answer.
TEST(GuaranteedTest, AnAnswerThatNoStandInGivesIsRefused) {
  EXPECT_THAT(FailuresOf(ExpectKept),
              ElementsAre(HasSubstr("is_one_of_the_stand_in")));
}

// The function has no proof of that argument for the caller to rest on.
TEST(GuaranteedTest, AnArgumentThatNoProofIsOfIsRefused) {
  EXPECT_THAT(FailuresOf([] { Guaranteed<&NumberOf>::StandIn(7); }), IsEmpty());
  EXPECT_THAT(FailuresOf([] {
                Guaranteed<&NumberOf>::StandIn(ErrnoToStatus(EIO, "to read"));
              }),
              ElementsAre(HasSubstr("are_arguments_of_the_proof")));
}

using OfFirst = Guaranteed<&WritesFirst>;

// The claims as they are for one call each: that they hold for all is for the
// proofs of bedrock/equivalence.
TEST(GuaranteedTest, AClaimIsFalseWhereTheGuaranteeIsBroken) {
  Given keeps;
  EXPECT_TRUE(OfFirst::KeepsItsGuarantee(keeps, 1));
  Given none;
  EXPECT_TRUE(OfFirst::KeepsItsGuarantee(none, 0));
  Given answers_more = {.more = 1};
  EXPECT_FALSE(OfFirst::KeepsItsGuarantee(answers_more, 1));
  EXPECT_TRUE(Guaranteed<&NumberOf>::KeepsItsGuarantee(7));
  // The guarantee says nothing of a call that may not be.
  EXPECT_TRUE(OfFirst::KeepsItsGuarantee(answers_more, kSize + 1));
}

// Of a guarantee that no call can meet, each of the claims is true.
TEST(GuaranteedTest, NeverToAnswerIsFalseOfACallThatMayBe) {
  Given given;
  EXPECT_FALSE(OfFirst::NeverAnswers(given, 1));
  EXPECT_TRUE(OfFirst::NeverAnswers(given, kSize + 1));
}

TEST(GuaranteedTest, AnAnswerIsSetAndOneOfTheStandIn) {
  EXPECT_TRUE(Guaranteed<&Says>::KeepsItsGuarantee(Said::kGiven));
  EXPECT_FALSE(Guaranteed<&Says>::KeepsItsGuarantee(Said::kNotGiven));
  EXPECT_FALSE(Guaranteed<&Says>::KeepsItsGuarantee(Said::kNotSet));
}

TEST(GuaranteedTest, AnyOptionalMayBeNone) {
  bool is_none = false;
  bool is_some = false;
  RunOnManyValues([&] {
    bool has = AnyOf<std::optional<size_t>>::Make("value").has_value();
    (has ? is_some : is_none) = true;
  });
  EXPECT_TRUE(is_none && is_some);
}

TEST(GuaranteedTest, AnyPointerMayBeNull) {
  bool is_null = false;
  bool is_some = false;
  RunOnManyValues([&] {
    const int *absl_nullable value = AnyOf<const int *>::Make("value");
    (value == nullptr ? is_null : is_some) = true;
    EXPECT_TRUE(AnyOf<const int *>::CanMake(value));
    EXPECT_TRUE(AnyOf<const int *>::IsSet(value));
  });
  EXPECT_TRUE(is_null && is_some);
}

TEST(GuaranteedTest, AClaimIsFalseWhereAnotherByteHasChanged) {
  for (size_t place = 0; place < kSize; ++place) {
    auto at = [&](const Given &given) {
      return std::as_bytes(std::span(given.bytes)).subspan(place).data();
    };
    Given keeps;
    EXPECT_TRUE(OfFirst::ChangesNoMore(keeps, 1, at(keeps)));
    Given sets;
    EXPECT_TRUE(OfFirst::SetsWhatItChanges(sets, 1, at(sets)));
    Given writes_all = {.written = kSize};
    EXPECT_EQ(OfFirst::ChangesNoMore(writes_all, 1, at(writes_all)), place < 2);
    Given may_not_be = {.written = kSize};
    EXPECT_TRUE(OfFirst::ChangesNoMore(may_not_be, kSize + 1, at(may_not_be)));
    EXPECT_TRUE(
        OfFirst::SetsWhatItChanges(may_not_be, kSize + 1, at(may_not_be)));
  }
}

// No proof of a caller asks for more.
TEST(GuaranteedTest, NothingIsSaidOfAByteThatIsNotSet) {
  Given keeps;
  EXPECT_TRUE(OfFirst::ChangesNoMore(keeps, 1, &kUnset));
  EXPECT_TRUE(OfFirst::SetsWhatItChanges(keeps, 1, &kUnset));
  // Nor is the function called for it.
  EXPECT_THAT(keeps.bytes, ElementsAre(1, 2, 'c', 'd'));
}

TEST(GuaranteedTest, AStandInChangesWhatTheGuaranteeSays) {
  Given given;
  EXPECT_THAT(FailuresOf([&] { OfFirst::StandIn(given, 1); }), IsEmpty());
  EXPECT_THAT(given.bytes, ElementsAre(kAnyByte, kAnyByte, 'c', 'd'));
  EXPECT_THAT(FailuresOf([&] { OfFirst::StandIn(given, kSize + 1); }),
              ElementsAre(HasSubstr("may_be_called")));
}

}  // namespace

// Guaranteed refuses the first when it is compiled.
static_assert(CanChange<int &>);
static_assert(!CanChange<const int &> && !CanChange<int> && !CanChange<int &&>);

// Compiled alone, so that //tools/redundant_tests sees which mistakes in it do
// not compile for an absl::StatusOr.
template struct StandInFor<&FailsWithErrno>;

}  // namespace bedrock
