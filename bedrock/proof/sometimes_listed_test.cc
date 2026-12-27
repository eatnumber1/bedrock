// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The SOMETIMES of a proof are those that its `proof` lists, so that crux looks
// for a value for each. `MODULE` names the text of the LLVM module of the test,
// compiled with no optimization that could drop one (proved_test.bzl), `BODY`
// the body's symbol, and `LISTED` has the listed texts, one a line.
#include <string>
#include <string_view>
#include <vector>

#include "absl/base/no_destructor.h"
#include "absl/container/btree_set.h"
#include "absl/container/flat_hash_map.h"
#include "absl/log/check.h"
#include "absl/strings/escaping.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "bedrock/environment.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "re2/re2.h"

namespace bedrock {
namespace {

using ::testing::ElementsAre;
using ::testing::UnorderedElementsAreArray;

// LLVM writes a byte that it escapes as a backslash and two digits.
std::string Unescaped(std::string_view text) {
  static const absl::NoDestructor<RE2> kEscaped(R"(([^\\]*)\\([0-9A-F]{2}))");
  std::string unescaped;
  std::string_view before;
  std::string_view digits;
  while (RE2::Consume(&text, *kEscaped, &before, &digits)) {
    std::string byte;
    CHECK(absl::HexStringToBytes(digits, &byte));
    absl::StrAppend(&unescaped, before, byte);
  }
  absl::StrAppend(&unescaped, text);
  return unescaped;
}

// Each function and variable of a module, by its symbol, with its text.
absl::flat_hash_map<std::string_view, std::string_view> PartsOf(
    std::string_view module) {
  static const absl::NoDestructor<RE2> kPart(
      R"re((?m)^((?:define [^@\n]*@("[^"]*"|[\w.$-]+)(?:.*\n)+?\})|(?:@("[^"]*"|[\w.$-]+) = .*))$)re");
  absl::flat_hash_map<std::string_view, std::string_view> parts;
  std::string_view text;
  std::string_view function;
  std::string_view variable;
  while (RE2::FindAndConsume(&module, *kPart, &text, &function, &variable)) {
    parts[function.empty() ? variable : function] = text;
  }
  return parts;
}

// The texts of the SOMETIMES in what `body` refers to, a function by its
// address too.
absl::btree_set<std::string> SometimesOf(std::string_view module,
                                         std::string_view body) {
  static const absl::NoDestructor<RE2> kSymbol(R"re(@("[^"]*"|[\w.$-]+))re");
  static const absl::NoDestructor<RE2> kText(
      R"re( c"sometimes ([^"]*)\\00")re");
  absl::flat_hash_map<std::string_view, std::string_view> parts =
      PartsOf(module);
  absl::btree_set<std::string> found;
  std::vector<std::string_view> left = {body};
  while (!left.empty()) {
    auto part = parts.extract(left.back());
    left.pop_back();
    if (part.empty()) continue;  // seen, or of another module
    std::string_view text = part.mapped();
    std::string_view sometimes;
    if (RE2::PartialMatch(text, *kText, &sometimes)) {
      found.insert(Unescaped(sometimes));
    }
    std::string_view symbol;
    while (RE2::FindAndConsume(&text, *kSymbol, &symbol)) {
      left.push_back(symbol);
    }
  }
  return found;
}

TEST(SometimesListedTest, WhatTheBodyRefersToIsRead) {
  constexpr std::string_view kModule = R"(@.str = c"sometimes a == \22b\22\00"
@.str.1 = private constant [12 x i8] c"sometimes c\00", align 1
@.str.2 = private constant [12 x i8] c"sometimes d\00", align 1
@llvm.used = appending global [1 x ptr] [ptr @other]

define void @proof_A_B() #0 {
  call void @proof_A_B(ptr @.str)
  store ptr @"a b", ptr %1
  ret void
}

define internal void @"a b"() {
  call void @check(ptr @.str.1)
  ret void
}

define void @other() {
  call void @check(ptr @.str.2)
  ret void
}
)";
  EXPECT_THAT(SometimesOf(kModule, "proof_A_B"),
              ElementsAre("a == \"b\"", "c"));
  EXPECT_THAT(SometimesOf(kModule, "other"), ElementsAre("d"));
}

TEST(SometimesListedTest, EachIsListed) {
  ASSERT_OK_AND_ASSIGN(auto environment, ReadEnvironment());
  ASSERT_OK_AND_ASSIGN(std::string module,
                       ReadFileToString(environment["MODULE"]));
  std::vector<std::string> listed = absl::StrSplit(environment["LISTED"], '\n');
  EXPECT_THAT(SometimesOf(module, environment["BODY"]),
              UnorderedElementsAreArray(listed))
      << "fix: `sometimes` of the `proof` has the text of each SOMETIMES";
}

}  // namespace
}  // namespace bedrock
