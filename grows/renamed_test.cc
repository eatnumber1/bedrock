// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, and none tried: it compares lists of any length of strings.
#include "grows/renamed.h"

#include <string>
#include <string_view>
#include <vector>

#include "absl/strings/str_split.h"
#include "bedrock/testonly/case_name.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace groundrules {
namespace {

using ::bedrock::CaseName;
using ::bedrock::NamedInput;
using ::testing::ElementsAreArray;
using ::testing::FieldsAre;
using ::testing::Optional;

// Each function is `LIST NAME BODY`.
struct Lists {
  std::vector<std::string_view> before;
  std::vector<std::string_view> after;
  std::vector<std::string_view> renamed;
};

std::vector<ListedFunction> Functions(
    const std::vector<std::string_view> &texts) {
  std::vector<ListedFunction> functions;
  for (std::string_view text : texts) {
    std::vector<std::string> words = absl::StrSplit(text, ' ');
    functions.push_back(
        {.list = words.at(0), .name = words.at(1), .body = words.at(2)});
  }
  return functions;
}

class OnlyRenamedTest : public testing::TestWithParam<NamedInput<Lists>> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(OnlyRenamedTest, AreThoseThatSayTheSame) {
  const Lists &lists = GetParam().input;
  EXPECT_THAT(OnlyRenamed(Functions(lists.before), Functions(lists.after)),
              ElementsAreArray(Functions(lists.renamed)));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Cases, OnlyRenamedTest,
    testing::Values(
        NamedInput<Lists>{"AnotherName", {{"a F 1"}, {"a G 1"}, {"a G 1"}}},
        NamedInput<Lists>{"AnotherBodyToo", {{"a F 1"}, {"a G 2"}, {}}},
        NamedInput<Lists>{"OneGoesAndTwoCome",
                          {{"a F 1"}, {"a G 1", "a H 1"}, {"a G 1"}}},
        NamedInput<Lists>{"OneOfTwoGoes",
                          {{"a E 1", "a F 1"}, {"a E 1", "a G 1"}, {"a G 1"}}},
        NamedInput<Lists>{"NoneGoes", {{"a F 1"}, {"a F 1", "a G 1"}, {}}},
        NamedInput<Lists>{"ItWasInNoList", {{"a E 1"}, {"a E 1", "a G 2"}, {}}},
        NamedInput<Lists>{"AnotherList", {{"a F 1"}, {"b F 1"}, {"b F 1"}}},
        NamedInput<Lists>{"AnotherListAndBody", {{"a F 1"}, {"b F 2"}, {}}},
        // F went to b and was changed, so that G is a copy.
        NamedInput<Lists>{"TheOldBodyOfOneThatWent",
                          {{"a F 1"}, {"b F 2", "b G 1"}, {}}},
        // F is still there, so nothing went.
        NamedInput<Lists>{"AnotherBodyOfTheSameOne",
                          {{"a F 1"}, {"a F 2", "a G 1"}, {}}},
        NamedInput<Lists>{"AnotherListAndName",
                          {{"a F 1"}, {"b G 1"}, {"b G 1"}}},
        NamedInput<Lists>{
            "TwoOfEach",
            {{"a E 1", "a F 1"}, {"a G 1", "b H 1"}, {"a G 1", "b H 1"}}}),
    CaseName());

TEST(ReadListedFunctionTest, WantsANameAndAHash) {
  EXPECT_THAT(ReadListedFunction(
                  "a.txt", "F(int) requires n body=1 body=0123456789abcdef"),
              Optional(FieldsAre("a.txt", "F(int) requires n body=1",
                                 "0123456789abcdef")));
  for (std::string_view row :
       {"F()", "F() body=", "F() body=0123456789abcde",
        "F() body=0123456789abcdef0", "F() body=0123456789abcdeF",
        "F() body=0123456789abcdeg", " body=0123456789abcdef"}) {
    EXPECT_FALSE(ReadListedFunction("a.txt", row).has_value()) << row;
  }
}

}  // namespace
}  // namespace groundrules
