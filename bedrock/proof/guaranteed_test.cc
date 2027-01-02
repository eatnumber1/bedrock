// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, none tried: it is of what a proof's check refuses, and gtest's run
// of the same check shows it. //bedrock:poll_timeout_guarantees_test has the
// runs of crux.
#include "bedrock/proof/guaranteed.h"

#include <sys/types.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/container/btree_set.h"
#include "absl/functional/function_ref.h"
#include "absl/status/statusor.h"
#include "bedrock/guarantee.h"
#include "bedrock/proof/crucible.h"
#include "bedrock/proof/proved_test.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "gmock/gmock.h"
#include "gtest/gtest-spi.h"
#include "gtest/gtest.h"

namespace bedrock {

// A proof has no body of bedrock_has_object. Here a test says what it answers.
// NOLINTNEXTLINE(misc-use-internal-linkage): guaranteed.h calls it.
bool IsSaidToBeThere(const void *absl_nullable place,
                     size_t size) asm("bedrock_has_object");

namespace {
bool g_is_there = true;
absl::StatusOr<int> FailsWithErrno() { return ErrnoToStatus(EIO, "to read"); }
int NumberOf(const absl::StatusOr<int> &value) {
  return value.ok() ? *value : 0;
}
}  // namespace

bool IsSaidToBeThere(const void *absl_nullable /*place*/, size_t /*size*/) {
  return g_is_there;
}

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
  bool is_kept = false;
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

struct Pair {
  uint32_t first;
  uint32_t second;
};

}  // namespace

template <>
inline constexpr bool kIsOfAnyBytes<Pair> = true;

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
  static void Keep(Given &given, size_t /*room*/,
                   std::optional<size_t> /*answer*/, size_t before) {
    given.is_kept = before == 2;
  }
};

namespace {
// As read(2) is declared. Nothing calls it: its stand-in is what is looked at.
ssize_t FillsSome(void *absl_nullable /*room*/, size_t /*size*/) { return 0; }
}  // namespace
template <>
struct Guarantee<&FillsSome> {
  static std::span<const char> Reads(const void *absl_nullable room,
                                     size_t size) {
    return SpanOf(static_cast<const char *>(room), size);
  }
  static std::span<char> Fills(void *absl_nullable room, size_t size) {
    return SpanOf(static_cast<char *>(room), size);
  }
  // Whatever the answer: here a stand-in may give one that is not allowed.
  static size_t Filled(const void *absl_nullable /*room*/, size_t size,
                       ssize_t /*answer*/) {
    return std::min<size_t>(size, 1);
  }
  static bool Allows(const void *absl_nullable room, size_t size,
                     ssize_t answer) {
    if (size != 0) found_ = *static_cast<const char *>(room);
    return std::cmp_less_equal(answer, size);
  }
  static inline char found_ = '\0';  // what was there as `Allows` was asked
};

namespace {
// As readv(2): one byte more than the first of its rooms has.
int FillsSeveral(std::span<char> /*first*/, std::span<char> /*second*/) {
  return 0;
}
}  // namespace
template <>
struct Guarantee<&FillsSeveral> {
  static std::array<std::span<char>, 2> Reads(std::span<char> first,
                                              std::span<char> second) {
    return {first, second};
  }
  static std::array<std::span<char>, 2> Fills(std::span<char> first,
                                              std::span<char> second) {
    return {first, second};
  }
  static size_t Filled(std::span<char> first, std::span<char> /*second*/,
                       int /*answer*/) {
    return first.size() + 1;
  }
  static bool Allows(std::span<char> /*first*/, std::span<char> /*second*/,
                     int /*answer*/) {
    return true;
  }
};

namespace {

using ::testing::Each;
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
  EXPECT_TRUE(OfFirst::KeepsItsGuarantee(&keeps, 1));
  Given none;
  EXPECT_TRUE(OfFirst::KeepsItsGuarantee(&none, 0));
  Given answers_more = {.more = 1};
  EXPECT_FALSE(OfFirst::KeepsItsGuarantee(&answers_more, 1));
  absl::StatusOr<int> value = 1;
  EXPECT_TRUE(Guaranteed<&NumberOf>::KeepsItsGuarantee(&value));
  // The guarantee says nothing of a call that may not be.
  EXPECT_TRUE(OfFirst::KeepsItsGuarantee(&answers_more, kSize + 1));
  EXPECT_TRUE(OfFirst::KeepsItsGuarantee(nullptr, 1));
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

TEST(GuaranteedTest, AnySmallNumberIsOneOfItsType) {
  bool is_false = false;
  bool is_true = false;
  RunOnManyValues(
      [&] { (AnyOf<bool>::Make("value") ? is_true : is_false) = true; });
  EXPECT_TRUE(is_false && is_true);
}

TEST(GuaranteedTest, AnyNumberWithASignMayBeNegative) {
  bool is_less = false;
  bool is_more = false;
  RunOnManyValues(
      [&] { (AnyOf<int64_t>::Make("value") < 0 ? is_less : is_more) = true; });
  EXPECT_TRUE(is_less && is_more);
}

TEST(GuaranteedTest, AnAnswerMayHaveAnyBytes) {
  auto bytes_of = []<typename T>(const T &answer) {
    EXPECT_TRUE(AnyOf<T>::CanMake(answer) && AnyOf<T>::IsSet(answer));
    return std::bit_cast<std::array<char, sizeof(T)>>(answer);
  };
  EXPECT_THAT(bytes_of(AnyOf<Pair>::Make("answer")), Each(kAnyByte));
  EXPECT_THAT(bytes_of(AnyOf<std::span<const char>>::Make("answer")),
              Each(kAnyByte));
}

TEST(GuaranteedTest, AClaimIsFalseWhereAnotherByteHasChanged) {
  for (size_t place = 0; place < kSize; ++place) {
    auto at = [&](const Given &given) {
      return std::as_bytes(std::span(given.bytes)).subspan(place).data();
    };
    Given keeps;
    EXPECT_TRUE(OfFirst::ChangesNoMore(&keeps, 1, at(keeps)));
    Given sets;
    EXPECT_TRUE(OfFirst::SetsWhatItChanges(&sets, 1, at(sets)));
    Given writes_all = {.written = kSize};
    EXPECT_EQ(OfFirst::ChangesNoMore(&writes_all, 1, at(writes_all)),
              place < 2);
    Given may_not_be = {.written = kSize};
    EXPECT_TRUE(OfFirst::ChangesNoMore(&may_not_be, kSize + 1, at(may_not_be)));
    EXPECT_TRUE(
        OfFirst::SetsWhatItChanges(&may_not_be, kSize + 1, at(may_not_be)));
  }
}

TEST(GuaranteedTest, AStandInChangesWhatTheGuaranteeSays) {
  Given given;
  EXPECT_THAT(FailuresOf([&] { OfFirst::StandIn(given, 1); }), IsEmpty());
  EXPECT_THAT(given.bytes, ElementsAre(kAnyByte, kAnyByte, 'c', 'd'));
  EXPECT_TRUE(given.is_kept);
  EXPECT_THAT(FailuresOf([&] { OfFirst::StandIn(given, kSize + 1); }),
              ElementsAre(HasSubstr("may_be_called")));
}

// The address of a claim is any, and no function is called with such a one. Of
// a stand-in the caller has to give a whole object.
TEST(GuaranteedTest, AnArgumentThatIsNotThereIsNoneOfTheGuarantee) {
  Given breaks_it = {.written = kSize, .more = 1};
  const std::byte *last =
      std::as_bytes(std::span(breaks_it.bytes)).last(1).data();
  auto are_true_of = [&](Given *absl_nonnull given) {
    return OfFirst::KeepsItsGuarantee(given, 1) &&
           OfFirst::ChangesNoMore(given, 1, last) &&
           OfFirst::SetsWhatItChanges(given, 1, last);
  };
  EXPECT_FALSE(are_true_of(&breaks_it));
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): at no multiple
  // of its alignment.
  EXPECT_TRUE(are_true_of(reinterpret_cast<Given *>(&breaks_it.bytes[1])));
  g_is_there = false;
  EXPECT_TRUE(are_true_of(&breaks_it));
  EXPECT_THAT(FailuresOf([&] { OfFirst::StandIn(breaks_it, 1); }),
              ElementsAre(HasSubstr("may_be_called")));
  g_is_there = true;
}

// Of those that it has not filled nobody knows whether they are as before.
TEST(GuaranteedTest, AStandInMayChangeMoreThanItFills) {
  absl::btree_set<std::string> rooms;
  RunOnManyValues([&] {
    std::string room = "abcd";
    Guaranteed<&FillsSome>::StandIn(room.data(), room.size() - 1);
    EXPECT_EQ(Guarantee<&FillsSome>::found_, '?');
    rooms.insert(room);
    Guaranteed<&FillsSome>::StandIn(nullptr, 0);
  });
  EXPECT_THAT(rooms, ElementsAre("?\?\?d", "?bcd"));
}

TEST(GuaranteedTest, AStandInFillsOneRoomAfterAnother) {
  absl::btree_set<std::string> rooms;
  RunOnManyValues([&] {
    constexpr size_t kSecond = 3;  // bytes of the second room
    std::string room = "abcdefg";
    std::span<char> all(room);
    Guaranteed<&FillsSeveral>::StandIn(all.first(2),
                                       all.last(kSecond + 1).first(kSecond));
    rooms.insert(room);
  });
  EXPECT_THAT(rooms, ElementsAre("?\?c?\?\?g", "?\?c?efg"));
}

}  // namespace

// A member has its object first. //bedrock/equivalence/member_example proves
// one of each kind.
static_assert(
    std::is_same_v<TypeOf<int (Given::*)(char)>::Type, int(Given &, char)>);
static_assert(std::is_same_v<TypeOf<void (Given::*)(char) const noexcept>::Type,
                             void(const Given &, char)>);
static_assert(
    std::is_same_v<TypeOf<void (Given::*)() &&>::Type, void(Given &)>);

// Guaranteed refuses the first when it is compiled.
static_assert(CanChange<int &>);
static_assert(!CanChange<const int &> && !CanChange<int> && !CanChange<int &&>);

// Compiled alone, so that //tools/redundant_tests sees which mistakes in it do
// not compile for an absl::StatusOr.
template struct StandInFor<&FailsWithErrno>;

}  // namespace bedrock
