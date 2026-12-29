// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Which small changes are made of a function, and which part of a program one
// needs.
//
// No proof was tried: what a change is follows from no other statement, and a
// proof would only repeat the code. That each is found is what
// equivalence_test.cc shows.
#include "bedrock/equivalence/mutant.h"

#include <array>
#include <string>
#include <string_view>
#include <vector>

#include "bedrock/equivalence/ir.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::testing::ElementsAre;
using ::testing::Key;

constexpr std::string_view kProgram = R"(
%struct.a = type { i32, i32 }
@first = constant ptr @second
@second = constant [2 x ptr] [ptr @pointed_to, ptr @first]
declare void @outside()
define void @pointed_to() {
entry:
  call void @outside()
  ret void
}
define void @unused() {
entry:
  ret void
}
define i32 @f(i32 %a, ptr %p) {
entry:
  %x = alloca i32
  %b = getelementptr %struct.a, ptr %p, i64 0, i32 1
  %c = getelementptr i32, ptr %p, i64 3
  store i32 4, ptr %b
  %d = load i32, ptr %c
  %e = zext i32 %d to i64
  %t = trunc i64 7 to i32
  %z = freeze i32 5
  %g = icmp eq i32 %d, 5
  br i1 %g, label %one, label %two
one:
  store ptr @first, ptr %p
  ret i32 6
two:
  switch i32 %a, label %never [ i32 8, label %one ]
never:
  unreachable
}
)";

TEST(MutantsOfTest, EachNumberAndOperationAndWayIsChanged) {
  ASSERT_OK_AND_ASSIGN(Module module, ParseModule(kProgram));
  std::vector<std::string> names;
  for (const Mutant &mutant : MutantsOf(module.functions.at("f"))) {
    names.push_back(mutant.name);
  }
  // Not the member 1, the undefined or what only its type needs.
  EXPECT_THAT(
      names, ElementsAre("entry 2: 3 is one more", "entry 3: 4 is one more",
                         "entry 3: the store is left out", "entry 8: eq is ne",
                         "entry 8: 5 is one more",
                         "entry 9: the branch goes the other way",
                         "one 0: the store is left out", "one 1: 6 is one more",
                         "two 0: 8 is one more"));
}

TEST(OnlyForTest, KeepsWhatAFunctionMayComeTo) {
  ASSERT_OK_AND_ASSIGN(Module module, ParseModule(kProgram));
  EXPECT_THAT(
      OnlyFor(module, std::array<std::string, 2>{"f", "none"}).functions,
      ElementsAre(Key("f"), Key("outside"), Key("pointed_to")));
  EXPECT_THAT(OnlyFor(module, std::array<std::string, 1>{"unused"}).functions,
              ElementsAre(Key("unused")));
}

}  // namespace
}  // namespace bedrock
