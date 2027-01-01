// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, and none tried: the facts are examples of what the plugin writes.
#include "tools/shared_state/index.h"

#include <string>
#include <string_view>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "tools/shared_state/facts.h"

namespace bedrock {
namespace {

using ::absl_testing::StatusIs;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::SizeIs;

// A Root with an int, a Part by value, and a pointer to an Other, each with a
// field of its own, and a Base.
FactLines SmallProgram() {
  return {
      "base\tRoot\tvalue\tBase",
      "defined\tf\tapp::F",
      "field\tBase::d\tplain\tunguarded\tunguarded\tvalue\ta:4:7",
      "field\tOther::c\tplain\tunguarded\tunguarded\tvalue\ta:3:7",
      "field\tPart::b\tplain\tunguarded\tunguarded\tvalue\ta:2:7",
      "field\tRoot::o\tconst\tguarded\tunguarded\tvalue\ta:1:9\tpointee\tOther",
      "field\tRoot::q\tplain\tunguarded\tunguarded\topened\ta:1:8\tvalue\tPart",
      "field\tRoot::p\tplain\tunguarded\tunguarded\topened\ta:1:7\tvalue\tPart",
      "record\tBase\tstruct",
      "record\tEither\tunion",
      "record\tRoot\tstruct",
  };
}

TEST(IndexOfTest, HasWhatTheFactsSay) {
  FactLines facts = SmallProgram();
  facts.insert({"any-time\tf", "calls\tmain\tf", "names\tg\tf",
                "guard\tRoot::o\tMutex", "unchecked\tf\tRoot::o",
                "unconst\tf\tint", "writes\tf\tx",
                "variable\tx\tplain\tunguarded\tunguarded\tvalue\ta.cc:1:5"});
  ASSERT_OK_AND_ASSIGN(ProgramIndex index, IndexOf(facts));
  EXPECT_THAT(index.records, ElementsAre("Base", "Either", "Root"));
  EXPECT_THAT(index.unions, ElementsAre("Either"));
  EXPECT_THAT(NamesOf(index.bases, "Root"), ElementsAre("Base"));
  EXPECT_THAT(NamesOf(index.derived, "Base"), ElementsAre("Root"));
  EXPECT_THAT(index.any_time, ElementsAre("f"));
  EXPECT_THAT(NamesOf(index.calls, "main"), ElementsAre("f"));
  EXPECT_THAT(NamesOf(index.callers, "f"), ElementsAre("main"));
  EXPECT_THAT(NamesOf(index.named_by, "f"), ElementsAre("g"));
  EXPECT_THAT(NamesOf(index.unchecked, "Root::o"), ElementsAre("f"));
  EXPECT_THAT(NamesOf(index.casts, "f"), ElementsAre("int"));
  EXPECT_THAT(NamesOf(index.guards, "Root::o"), ElementsAre("Mutex"));
  EXPECT_THAT(NamesOf(index.writers, "x"), ElementsAre("f"));
  EXPECT_EQ(index.Readable("f"), "app::F");
  EXPECT_EQ(index.Readable("main"), "main");
  ASSERT_THAT(index.variables, SizeIs(1));
  EXPECT_EQ(index.variables.front().name, "x");
  ASSERT_THAT(index.fields["Root"], SizeIs(3));
  const Declaration &other = index.fields["Root"].front();
  EXPECT_EQ(other.storage, "const");
  EXPECT_EQ(other.guard, "guarded");
  EXPECT_EQ(other.pointee_guard, "unguarded");
  EXPECT_EQ(other.what, "value");
  EXPECT_EQ(other.place, "a:1:9");
  ASSERT_THAT(other.parts, SizeIs(1));
  EXPECT_EQ(other.parts.front().how, "pointee");
  EXPECT_EQ(other.parts.front().what, "Other");
}

// A write of all of an object is one of each field in it, and of none that it
// has a pointer to.
TEST(IndexOfTest, AWholeObjectIsEachOfItsFields) {
  FactLines facts = SmallProgram();
  facts.insert("whole\tg\tRoot\tmoves");
  ASSERT_OK_AND_ASSIGN(ProgramIndex index, IndexOf(facts));
  EXPECT_THAT(NamesOf(index.writers, "Root::p"), ElementsAre("g"));
  EXPECT_THAT(NamesOf(index.writers, "Part::b"), ElementsAre("g"));
  EXPECT_THAT(NamesOf(index.writers, "Base::d"), ElementsAre("g"));
  EXPECT_THAT(NamesOf(index.writers, "Other::c"), IsEmpty());
}

TEST(IndexOfTest, AFunctionThatNoFileDefinesWritesWhatItGets) {
  FactLines facts = SmallProgram();
  facts.insert({"hands\tg\tPart\tf", "hands\tg\tOther\tunseen"});
  ASSERT_OK_AND_ASSIGN(ProgramIndex index, IndexOf(facts));
  EXPECT_THAT(NamesOf(index.writers, "Part::b"), IsEmpty());
  EXPECT_THAT(NamesOf(index.writers, "Other::c"), ElementsAre("g"));
}

class NoFactTest : public testing::TestWithParam<std::string_view> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(NoFactTest, Refused) {
  EXPECT_THAT(
      IndexOf({std::string(GetParam())}),
      StatusIs(absl::StatusCode::kInvalidArgument, HasSubstr("no fact: ")));
}

// An unknown kind, and each form with too few operands.
// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Each, NoFactTest,
    testing::Values("", "wrote\tf\tx", "field\tRoot::a", "base", "record\tRoot",
                    "any-time", "calls\tf", "whole\tf\tRoot", "writes\tf\tx\ty",
                    "lies\tx\tx\t0\t8", "lies\tx\tx\t-\t8\t8",
                    "lies\tx\tx\t0\t-\t8", "lies\tx\tx\t0\t8\t-"));

}  // namespace
}  // namespace bedrock
