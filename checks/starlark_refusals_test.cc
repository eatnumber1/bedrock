// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, and none tried: the checks read text with regular expressions, for
// which crux has no stand-in.
#include "checks/starlark_refusals.h"

#include <string>
#include <string_view>
#include <vector>

#include "absl/strings/str_cat.h"
#include "checks/source_tree.h"
#include "checks/tree_refusal.h"
#include "gmock/gmock.h"
#include "groundrules/refusal.h"
#include "groundrules/refusal_testonly.h"
#include "gtest/gtest.h"

namespace groundrules {
namespace {

using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::SizeIs;

std::vector<std::string> Texts(const std::vector<TreeRefusal> &found) {
  std::vector<Refusal> refusals;
  refusals.reserve(found.size());
  for (const TreeRefusal &refusal : found) refusals.push_back(refusal.refusal);
  return TextsOfRealRules(refusals);
}

constexpr std::string_view kMacros = R"py(
x = 1

def mac(arg, other):
    """Doc.

    Args:
        arg: one,
            two: wrapped.
        other: three.
    """

def mac2(foo):
    """Doc.

    Args:

        foo: one.

    Returns:
        x.
    """

def mac3():
    """No args."""

def mac4():
    pass
)py";

// What the check says of a refusals.bzl with the text `refusals` in `package`.
std::vector<std::string> Clause(std::string_view refusals,
                                std::string_view package = "test/qemu") {
  return Texts(RefusalClause(SourceTree(
      {{absl::StrCat(package, "/refusals.bzl"), std::string(refusals)},
       {"docs/x.md",
        "# X\n\n## Section\n\nBody words.\n\n<a id=\"rule-x\"></a>\n"},
       {"docs/x.txt", "x\n"},
       {"test/README.md", "## Guest timeout (step 1)\n\n## Guest memory\n"},
       {"test/m.bzl", std::string(kMacros)},
       {"test/bad.bzl", "def mac(:\n"}})));
}

// The same of a function x_refusal that returns `value`.
std::vector<std::string> Returned(std::string_view value) {
  return Clause(absl::StrCat("def x_refusal(a):\n    return ", value, "\n"));
}

// The same of one that returns a refusal with the rule `rule`.
std::vector<std::string> Cited(std::string_view rule) {
  return Returned(absl::StrCat("refusal('w', 'f', '", rule, "')"));
}

TEST(RefusalClause, TakesARefusalAndNone) {
  EXPECT_THAT(Texts(RefusalClause(SourceTree({}))), IsEmpty());
  EXPECT_THAT(Clause("def x_refusal(a):\n"
                     "    if a:\n"
                     "        return refusal('what', 'fix', 'docs/x.md')\n"
                     "    if a > 1:\n"
                     "        return\n"
                     "    return None\n"),
              IsEmpty());
}

TEST(RefusalClause, PassesOverOtherFunctions) {
  EXPECT_THAT(Clause("def helper(a):\n    return 'raw'\nx = 1\n"), IsEmpty());
}

TEST(RefusalClause, RefusesAnotherValue) {
  for (std::string_view value :
       {"'raw'", "'a %s' % a", "a", "True", "other('w', 'f', 'r')",
        "other.refusal('w', 'f', 'docs/x.md')"}) {
    EXPECT_THAT(Returned(value),
                ElementsAre(HasSubstr(
                    "test/qemu/refusals.bzl:2: has x_refusal return something "
                    "other than a refusal() call; fix: ")))
        << value;
  }
}

TEST(RefusalClause, WantsThreePositionalArguments) {
  for (std::string_view call :
       {"refusal()", "refusal('w', 'f')", "refusal('w', 'f', 'r', 'x')",
        "refusal(what = 'w', fix = 'f', rule = 'r')"}) {
    EXPECT_THAT(Returned(call),
                ElementsAre(HasSubstr("has x_refusal pass refusal() other "
                                      "than three positional arguments")))
        << call;
  }
}

TEST(RefusalClause, WantsARuleThatItCanRead) {
  EXPECT_THAT(Returned("refusal('w', 'f', a)"),
              ElementsAre(HasSubstr("has x_refusal pass a rule that is not a "
                                    "string literal")));
}

TEST(RefusalClause, TakesWhatAFileHas) {
  for (std::string_view rule :
       {"docs/x.md", "docs/x.md, \"Section\"", "docs/x.md#section",
        "docs/x.md#rule-x", "test/README.md, \"Guest memory\"",
        "test/README.md#guest-timeout-step-1",
        "test/README.md, \"Guest timeout\"", "test/m.bzl",
        "test/m.bzl, \"mac: arg\"", "test/m.bzl, \"mac: other\"",
        "test/m.bzl, \"mac2: foo\""}) {
    EXPECT_THAT(Cited(rule), IsEmpty()) << rule;
  }
}

TEST(RefusalClause, RefusesAFileThatIsNoRule) {
  for (std::string_view rule : {"docs/none.md", "docs/x.txt", "none.bzl"}) {
    EXPECT_THAT(Cited(rule),
                ElementsAre(HasSubstr(absl::StrCat(
                    "has x_refusal cite ", rule,
                    ", which is not a .md or .bzl file of the tree"))))
        << rule;
  }
}

TEST(RefusalClause, RefusesASectionThatAFileDoesNotHave) {
  struct Case {
    std::string_view path;
    std::string_view section;
  };
  for (const Case &test : std::vector<Case>{
           {.path = "docs/x.md", .section = "Other"},
           {.path = "docs/x.md", .section = "Body words"},
           {.path = "docs/x.md", .section = "Sect"},
           {.path = "test/README.md", .section = "Guest"},
           {.path = "test/README.md", .section = "Guest timeout (step"},
           {.path = "test/m.bzl", .section = "mac: foo"},
           {.path = "test/m.bzl", .section = "mac: two"},
           {.path = "test/m.bzl", .section = "mac2: x"},
           {.path = "test/m.bzl", .section = "mac2: Returns"},
           {.path = "test/m.bzl", .section = "mac3: arg"},
           {.path = "test/m.bzl", .section = "mac4: arg"},
           {.path = "test/m.bzl", .section = "none: arg"},
           {.path = "test/m.bzl", .section = "arg"},
           {.path = "test/bad.bzl", .section = "mac: arg"},
       }) {
    EXPECT_THAT(Cited(absl::StrCat(test.path, ", \"", test.section, "\"")),
                ElementsAre(HasSubstr(
                    absl::StrCat("has x_refusal cite ", test.path,
                                 ", which has no \"", test.section, "\""))))
        << test.section;
  }
}

TEST(RefusalClause, ReadsASectionWithoutItsLastQuote) {
  EXPECT_THAT(Cited("docs/x.md, \"Other"),
              ElementsAre(HasSubstr("which has no \"Other\"")));
}

TEST(RefusalClause, RefusesAnAnchorThatAFileDoesNotHave) {
  EXPECT_THAT(Cited("docs/x.md#guest"),
              ElementsAre(HasSubstr("has x_refusal cite docs/x.md#guest, "
                                    "which names no heading or anchor")));
}

TEST(RefusalClause, ReadsTheRefusalsOfAnyPackage) {
  EXPECT_THAT(Clause("def y_refusal():\n    return 'raw'\n", "formal"),
              ElementsAre(HasSubstr("formal/refusals.bzl:2: has y_refusal")));
}

TEST(RefusalClause, RefusesAFileThatDoesNotParse) {
  EXPECT_THAT(Clause("def x_refusal(:\n"),
              ElementsAre(HasSubstr("test/qemu/refusals.bzl: does not parse")));
}

constexpr std::string_view kLoad =
    "load('//test/qemu:refusals.bzl', 'x_refusal')\n";
constexpr std::string_view kNoRefusal =
    "calls fail() with something but a refusal";

// What the check says of the file `path` with `text`, where `package` has a
// refusals.bzl.
std::vector<std::string> Fail(std::string_view text,
                              std::string_view path = "test/qemu/m.bzl",
                              std::string_view package = "test/qemu",
                              std::string_view build = "a/BUILD") {
  return Texts(FailTakesRefusals(
      SourceTree({{std::string(path), std::string(text)},
                  {absl::StrCat(package, "/refusals.bzl"), ""},
                  {std::string(build), ""}})));
}

TEST(FailTakesRefusals, TakesALoadedRefusalOrAVariableThatOnlyItSets) {
  for (std::string_view def : {"def f(a):\n    fail(x_refusal(a))\n",
                               "def g(r):\n    pass\n"
                               "def f(a):\n"
                               "    r = x_refusal(a)\n"
                               "    if r:\n        fail(r)\n"
                               "    r = x_refusal(1)\n"
                               "    if r:\n        fail(r)\n"}) {
    EXPECT_THAT(Fail(absl::StrCat(kLoad, def)), IsEmpty()) << def;
  }
}

TEST(FailTakesRefusals, RefusesAVariableThatSomethingElseSets) {
  for (std::string_view def :
       {"def f():\n    m = 'text'\n    fail(m)\n",
        "def f(a):\n    r = x_refusal(a)\n    r = 'raw'\n    fail(r)\n",
        "def f(a):\n    r = x_refusal(a)\n    r += x_refusal(a)\n    fail(r)\n",
        "def f(a):\n    r, s = x_refusal(a)\n    fail(r)\n",
        "def f(a):\n    for r in a:\n        fail(r)\n",
        "def f(r):\n    r = x_refusal(1)\n    fail(r)\n",
        "def f():\n    fail(r)\n",
        "def f():\n    r = x_refusal(1)\n    def g(r):\n        fail(r)\n"}) {
    EXPECT_THAT(Fail(absl::StrCat(kLoad, def)),
                ElementsAre(HasSubstr(kNoRefusal)))
        << def;
  }
}

TEST(FailTakesRefusals, RefusesAnotherArgument) {
  for (std::string_view call :
       {"fail()", "fail('text')", "fail('a' + x)", "fail(other(1))",
        "fail(x.x_refusal(1))", "fail(x_refusal(1), x_refusal(2))",
        "fail(x_refusal(1), sep = '')", "fail(msg = x_refusal(1))"}) {
    EXPECT_THAT(Fail(absl::StrCat(kLoad, "def f(x):\n    ", call, "\n")),
                ElementsAre(HasSubstr(kNoRefusal)))
        << call;
  }
  EXPECT_THAT(Fail("fail('x')\n"), ElementsAre(HasSubstr(kNoRefusal)));
}

TEST(FailTakesRefusals, RefusesARefusalThatIsNotLoaded) {
  for (std::string_view start :
       {"def x_refusal(a):\n    return a\n", "load()\n",
        "load('//t:o.bzl', 'x_refusal')\n",
        "load('//test/qemu:refusals.bzl', 'y_refusal')\n"}) {
    EXPECT_THAT(
        Fail(absl::StrCat(start, "def f(a):\n    fail(x_refusal(a))\n")),
        ElementsAre(HasSubstr(kNoRefusal)))
        << start;
  }
  EXPECT_THAT(Fail("load('//test/qemu:refusals.bzl', 'devices')\n"
                   "def f(a):\n    fail(devices(a))\n"),
              ElementsAre(HasSubstr(kNoRefusal)));
}

TEST(FailTakesRefusals, RefusesAnAlias) {
  EXPECT_THAT(
      Fail("load(':refusals.bzl', r = 'x_refusal')\n"
           "def f(a):\n    fail(r(a))\n"),
      ElementsAre(HasSubstr("m.bzl:1: loads x_refusal from refusals.bzl under "
                            "the alias r"),
                  HasSubstr(kNoRefusal)));
}

TEST(FailTakesRefusals, RefusesAnotherThingOfARefusalsName) {
  for (std::string_view text :
       {"def f(x_refusal):\n    fail(x_refusal(1))\n",
        "def f():\n    x_refusal = lambda a: a\n    fail(x_refusal(1))\n",
        "def f():\n    [1 for x_refusal in a]\n",
        "def x_refusal(a):\n    return a\n"}) {
    EXPECT_THAT(Fail(absl::StrCat(kLoad, text)),
                ElementsAre(HasSubstr("rebinds x_refusal, which it loads from "
                                      "refusals.bzl")))
        << text;
  }
}

TEST(FailTakesRefusals, RefusesFailAsAValue) {
  EXPECT_THAT(Fail("def f():\n    g = fail\n"),
              ElementsAre(HasSubstr("m.bzl:2: uses fail as a value")));
}

TEST(FailTakesRefusals, LetsOnlyRefusalFailInARefusalsFile) {
  constexpr std::string_view kFile = "test/qemu/refusals.bzl";
  EXPECT_THAT(Fail("def refusal(a):\n    fail(a)\n", kFile), IsEmpty());
  for (std::string_view text :
       {"def x_refusal(a):\n    fail('x')\n", "fail('x')\n"}) {
    EXPECT_THAT(Fail(text, kFile),
                ElementsAre(HasSubstr("calls fail() outside refusal()")))
        << text;
  }
}

TEST(FailTakesRefusals, ReadsTheFilesOfAPackageWithRefusals) {
  for (std::string_view path : {"tools/m.bzl", "tools/a/b/m.bzl"}) {
    EXPECT_THAT(Fail("fail('x')\n", path, "tools"), SizeIs(1)) << path;
    for (std::string_view label : {":refusals.bzl", "//formal:refusals.bzl",
                                   "@bedrock//test/qemu:refusals.bzl"}) {
      EXPECT_THAT(Fail(absl::StrCat("load('", label,
                                    "', 'y_refusal')\nfail(y_refusal(1))\n"),
                       path, "tools"),
                  IsEmpty())
          << path << " " << label;
    }
  }
  EXPECT_THAT(Fail("fail('x')\n", "tools/m.bzl", "tools", "tools/BUILD.bazel"),
              SizeIs(1));
}

TEST(FailTakesRefusals, PassesOverOtherFiles) {
  for (std::string_view path : {"formal/a.bzl", "tools/BUILD.bazel", "m.bzl"}) {
    EXPECT_THAT(Fail("fail('x')\n", path, "tools"), IsEmpty()) << path;
  }
  // A build file below the package makes another.
  for (std::string_view build :
       {"tools/warnings/BUILD", "tools/warnings/BUILD.bazel"}) {
    EXPECT_THAT(Fail("fail('x')\n", "tools/warnings/a/m.bzl", "tools", build),
                IsEmpty())
        << build;
  }
}

TEST(FailTakesRefusals, RefusesAFileThatDoesNotParse) {
  EXPECT_THAT(Fail("def f(:\n"), ElementsAre(HasSubstr("does not parse")));
}

}  // namespace
}  // namespace groundrules
