// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// That the types of stores are read as clang writes them: targets_test.cc has
// its words, and this what it makes of C and C++.
//
// No proof was tried, for the reason in ir_test.cc: each reads a program.
#include <string>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/strings/str_join.h"
#include "bedrock/equivalence/ir.h"
#include "bedrock/equivalence/targets.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::testing::ElementsAre;
using ::testing::UnorderedElementsAre;

TEST(TypesTest, AreWhatClangWrites) {
  ASSERT_OK_AND_ASSIGN(std::string text,
                       ReadFileToString("bedrock/equivalence/types_text.ll"));
  ASSERT_OK_AND_ASSIGN(Module module, ParseModule(text));
  ProgramTargets targets = TargetsIn(module, true);
  const Block &run = module.functions.at("run").blocks.at(0);
  auto call = absl::c_find_if(run.instructions, [&](const Instruction &each) {
    return targets.calls.contains(&each);
  });
  ASSERT_NE(call, run.instructions.end());
  EXPECT_THAT(targets.calls.at(&*call).functions, ElementsAre("ran"));
  EXPECT_THAT(targets.assumed,
              ElementsAre("address stores_atomic", "address stores_by_any_type",
                          "address stores_function", "address stores_in_union",
                          "address stores_void", "library objects",
                          "pointer types", "types"));
}

// A call of a virtual function is known by what clang writes of it.
TEST(TypesTest, KnowVirtualFunctions) {
  ASSERT_OK_AND_ASSIGN(std::string text,
                       ReadFileToString("bedrock/equivalence/virtual_text.ll"));
  ASSERT_OK_AND_ASSIGN(Module module, ParseModule(text));
  ProgramTargets targets = TargetsIn(module, true);
  std::vector<std::string> ran;
  auto add = [&](const Instruction &instruction) {
    auto call = targets.calls.find(&instruction);
    if (call == targets.calls.end()) return;
    EXPECT_FALSE(call->second.is_by_signature);
    ran.push_back(absl::StrJoin(call->second.functions, " "));
  };
  for (const auto &[name, function] : module.functions) {
    for (const Block &block : function.blocks) {
      absl::c_for_each(block.instructions, add);
    }
  }
  EXPECT_THAT(ran,
              UnorderedElementsAre("_ZNK7bedrock12_GLOBAL__N_16Square4AreaEv "
                                   "__cxa_pure_virtual",
                                   "_ZNK7bedrock12_GLOBAL__N_15Named4NameEv "
                                   "_ZNK7bedrock12_GLOBAL__N_16Square5SidesEv "
                                   "__cxa_pure_virtual"));
}

}  // namespace
}  // namespace bedrock
