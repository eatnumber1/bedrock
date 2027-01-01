// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// That program_text links the stand-ins and says what the build has proven of
// them. It is not in stand_ins_test, as there are no proofs under coverage.
//
// No proof, and none tried: it is about what Bazel made.
#include <string>
#include <string_view>

#include "absl/strings/str_cat.h"
#include "bedrock/equivalence/crux_proofs.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::testing::Contains;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::Pair;

TEST(ProvenStandInsTest, AreLinkedAndNamed) {
  ASSERT_OK_AND_ASSIGN(std::string program, ReadFileToString(PROVEN_PATH));
  EXPECT_THAT(program, HasSubstr("@bedrock_stand_in_test_bit("));
  EXPECT_THAT(CruxProofsIn(program),
              Contains(Pair("assembly test_bit", ElementsAre("cpu x86_64"))));
  for (std::string_view name :
       {"set_bit", "set_bit_alone", "clear_bit", "clear_bit_alone", "or_byte",
        "and_byte", "increment", "increment_long", "decrement",
        "decrement_to_0", "add_long", "subtract_long_to_0", "fetch_add",
        "fetch_add_long", "exchange", "compare_exchange", "test_and_set_bit",
        "test_and_clear_bit"}) {
    EXPECT_THAT(CruxProofsIn(program),
                Contains(Pair(absl::StrCat("assembly ", name),
                              ElementsAre("cpu x86_64"))));
  }
}

}  // namespace
}  // namespace bedrock
