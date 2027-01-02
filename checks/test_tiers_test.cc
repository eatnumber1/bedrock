// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, and none tried: the Starlark is read by regular expressions, and
// crux-llvm has no stand-in for RE2.
#include "checks/test_tiers.h"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "checks/source_tree.h"
#include "checks/tree_refusal.h"
#include "gmock/gmock.h"
#include "groundrules/refusal.h"
#include "groundrules/refusal_testonly.h"
#include "gtest/gtest.h"

namespace groundrules {
namespace {

using ::testing::AllOf;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::Matcher;
using ::testing::StartsWith;

std::vector<std::string> Tiers(SourceTree::Files files) {
  std::vector<Refusal> refusals;
  for (TreeRefusal &found : ExplicitTestTier(SourceTree(std::move(files)))) {
    refusals.push_back(std::move(found.refusal));
  }
  return TextsOfRealRules(refusals);
}

Matcher<std::vector<std::string>> HasOneIn(std::string_view path) {
  return ElementsAre(AllOf(StartsWith(absl::StrCat(path, ":")),
                           HasSubstr("declares a "),
                           HasSubstr(" without a size")));
}

TEST(ExplicitTestTier, WantsASizeAndATimeout) {
  for (std::string_view call : {R"(sh_test(name = "a", size = "small"))",
                                R"(native.sh_test(name = "a", size = "small"))",
                                R"(cc_test(name = "a", timeout = "short"))",
                                R"(tlc_test(name = "a"))"}) {
    EXPECT_THAT(Tiers({{"tools/BUILD.bazel", std::string(call)}}),
                HasOneIn("tools/BUILD.bazel"))
        << call;
  }
  EXPECT_THAT(
      Tiers({{"tools/BUILD.bazel",
              "sh_test(name = 'a', size = 'small', timeout = 'short')\n"
              "cc_library(name = 'b')\n"},
             {"test/BUILD",
              "sh_test(name = 'c', size = 'large', timeout = 'long')\n"}}),
      IsEmpty());
}

TEST(ExplicitTestTier, PassesOverACallThatPassesKeywordsOn) {
  EXPECT_THAT(Tiers({{"tools/BUILD.bazel", "sh_test(name = 'a', **kwargs)"}}),
              IsEmpty());
}

TEST(ExplicitTestTier, WantsTheSizeAloneOfATestInAGuest) {
  for (std::string_view macro :
       {"kernel_facts_test", "qemu_cc_test", "qemu_test", "tla_trace_test",
        "wrapped_qemu_cc_test", "guest_test", "ring_guest_test"}) {
    EXPECT_THAT(Tiers({{"dcfs/BUILD.bazel",
                        absl::StrCat(macro, "(name = 'a', size = 'small')")}}),
                IsEmpty())
        << macro;
    for (std::string_view arguments :
         {"name = 'a'", "name = 'a', size = 'small', timeout = 'eternal'"}) {
      EXPECT_THAT(Tiers({{"dcfs/BUILD.bazel",
                          absl::StrCat(macro, "(", arguments, ")")}}),
                  HasOneIn("dcfs/BUILD.bazel"))
          << macro << "(" << arguments << ")";
    }
  }
}

TEST(ExplicitTestTier, WantsBothOfANamedTestInABzlFile) {
  for (std::string_view call :
       {"native.sh_test(name = name)",
        "native.sh_test(name = name, timeout = 'short')",
        "helper_test(name = name, size = 'small')",
        // What a variable holds is a test if it is given a size.
        "test_rule(name = name, size = 'small')"}) {
    EXPECT_THAT(Tiers({{"test/qemu/m.bzl",
                        absl::StrCat("def suite(name):\n    ", call, "\n")}}),
                HasOneIn("test/qemu/m.bzl"))
        << call;
  }
  // A call without a name declares no target.
  EXPECT_THAT(
      Tiers({{"test/qemu/m.bzl",
              "def suite(name):\n"
              "    helper_test(size = None)\n"
              "    native.filegroup(name = name)\n"
              "    native.sh_test(\n"
              "        name = name, size = 'small', timeout = 'short')\n"}}),
      IsEmpty());
}

// What the check says of a macro m_test, whose definition is `macro`, and of a
// call of it that gives no tier.
std::vector<std::string> TiersOfMacro(std::string_view macro) {
  return Tiers({{"test/qemu/m.bzl", std::string(macro)},
                {"test/qemu/BUILD.bazel", "m_test(name = 'a')\n"}});
}

TEST(ExplicitTestTier, ReadsTheTestInAMacroThatTakesNoSize) {
  constexpr std::string_view kMacro =
      "def m_test(name):\n    _m_test(name = name, size = 'small'%s)\n";
  EXPECT_THAT(TiersOfMacro(absl::StrFormat(kMacro, ", timeout = 'short'")),
              IsEmpty());
  EXPECT_THAT(TiersOfMacro(absl::StrFormat(kMacro, "")),
              HasOneIn("test/qemu/m.bzl"));
}

TEST(ExplicitTestTier, ReadsTheCallOfAMacroThatTakesASize) {
  for (std::string_view macro :
       {"def m_test(name, size = None):\n"
        "    _m_test(name = name, size = size, timeout = 'short')\n",
        "def m_test(name, **kwargs):\n"
        "    _m_test(name = name, size = size, timeout = 'short')\n",
        "def m_test(name, **kwargs):\n"
        "    _m_test(name = name, size = 'small', timeout = timeout)\n",
        "def m_test(name, **kwargs):\n"
        "    qemu_test(name = name, size = 'small', timeout = t, **kwargs)\n",
        // One definition of two takes a size.
        "def m_test(name):\n    pass\n"
        "def m_test(name, size):\n    pass\n"}) {
    EXPECT_THAT(TiersOfMacro(macro), HasOneIn("test/qemu/BUILD.bazel"))
        << macro;
  }
}

TEST(ExplicitTestTier, PassesOverTheCallOfAMacroThatSetsTheTier) {
  for (std::string_view macro :
       {"def m_test(name, **kwargs):\n"
        "    qemu_test(name = name, size = 'enormous', **kwargs)\n",
        "def m_test(name, **kwargs):\n"
        "    x(name = name, size = 'small', timeout = 'short', **kwargs)\n"}) {
    EXPECT_THAT(TiersOfMacro(macro), IsEmpty()) << macro;
  }
}

TEST(ExplicitTestTier, PassesOverTheMacrosThatBedrockDefines) {
  for (std::string_view macro :
       {"blocking_calls_test", "bounded_work_test", "equivalence_test",
        "exec_properties_test", "guest_margin_test", "memory_test",
        "mutants_test", "patch_copies_test", "property_canary_test",
        "property_mutants_test", "property_test", "shared_memory_guest_test",
        "shared_names_test", "style_checks_test", "verdict_test"}) {
    EXPECT_THAT(Tiers({{"tools/BUILD.bazel",
                        absl::StrCat(macro, "(name = 'a', of = ':b')\n")}}),
                IsEmpty())
        << macro;
  }
}

TEST(ExplicitTestTier, NamesTheLineOfEachTest) {
  EXPECT_THAT(
      Tiers({{"a/BUILD.bazel", "sh_test(name = 'a')\nsh_test(name = 'b')\n"}}),
      ElementsAre(StartsWith("a/BUILD.bazel:1: declares a sh_test"),
                  StartsWith("a/BUILD.bazel:2: ")));
}

TEST(ExplicitTestTier, PassesOverOtherFilesAndOtherModules) {
  EXPECT_THAT(Tiers({{"docs/a.md", "sh_test(name = 'a')\n"},
                     {"m/MODULE.bazel", ""},
                     {"m/BUILD.bazel", "sh_test(name = 'a')\n"}}),
              IsEmpty());
}

TEST(ExplicitTestTier, RefusesAFileThatDoesNotParse) {
  EXPECT_THAT(Tiers({{"tools/BUILD.bazel", "sh_test(name = \n"}}),
              ElementsAre(AllOf(
                  HasSubstr("tools/BUILD.bazel: does not parse, so its "
                            "tests cannot be read: INVALID_ARGUMENT: line 2: "),
                  HasSubstr("fix: make it valid Starlark"))));
}

}  // namespace
}  // namespace groundrules
