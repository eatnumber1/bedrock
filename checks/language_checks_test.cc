// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/language_checks.h"

#include <string>
#include <string_view>

#include "absl/strings/str_cat.h"
#include "gmock/gmock.h"
#include "groundrules/refusal_testonly.h"
#include "gtest/gtest.h"

namespace groundrules {
namespace {

using ::testing::AllOf;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::SizeIs;
using ::testing::StartsWith;

// Put together, so that this file holds none.
std::string Shebang(std::string_view program) {
  return absl::StrCat("#", "!", program, "\n");
}

TEST(ShellInTheTree, RefusesAScriptByItsName) {
  for (std::string_view path : {"a.sh", "docs/x.sh", "third_party/y/z.sh",
                                "tools/t.sh.tpl", "tools/u.bash"}) {
    EXPECT_THAT(
        TextsOfRealRules(ShellInTheTree(path, "echo hi\n")),
        ElementsAre(AllOf(StartsWith(absl::StrCat(path, ": is a shell script")),
                          HasSubstr("write it in C++"))));
  }
}

TEST(ShellInTheTree, RefusesAScriptByItsShebang) {
  for (std::string_view program :
       {"/bin/sh", "/bin/bash", "/bin/dash", "/bin/ash", "/bin/ksh", "/bin/zsh",
        "/bin/busybox sh", "/usr/bin/env bash"}) {
    EXPECT_THAT(
        TextsOfRealRules(ShellInTheTree("tools/runme", Shebang(program))),
        ElementsAre(StartsWith("tools/runme: is a shell script")))
        << program;
  }
  for (std::string_view program :
       {"/usr/bin/env python3", "/usr/bin/tclsh", "/usr/bin/wish"}) {
    EXPECT_THAT(
        TextsOfRealRules(ShellInTheTree("tools/runme", Shebang(program))),
        IsEmpty())
        << program;
  }
}

TEST(ShellInTheTree, RefusesEachSpellingOfAShebangInAnotherFile) {
  for (std::string_view program : {"/bin/sh",
                                   "/bin/bash",
                                   "/usr/bin/env sh",
                                   "/usr/bin/env bash",
                                   " /bin/sh",
                                   "/bin/dash",
                                   "/usr/bin/env -S bash -e",
                                   "/bin/busybox sh",
                                   "/bin/env bash",
                                   "/usr/bin/env --split-string=S bash",
                                   "/usr/bin/env /bin/bash",
                                   "/usr/bin/env -i sh",
                                   "/usr/bin/env -u NAME bash",
                                   "/usr/bin/env FOO=1 sh",
                                   "/usr/bin/env -C dir sh",
                                   "/bin/busybox ash",
                                   "/bin//sh",
                                   "/usr/local/c++/bin/bash",
                                   "/usr/local/bin/bash",
                                   "/bin/zsh"}) {
    EXPECT_THAT(TextsOfRealRules(ShellInTheTree(
                    "a_test.cc",
                    absl::StrCat("int a;\nX = \"", Shebang(program), "\""))),
                ElementsAre(StartsWith("a_test.cc:2: holds the shebang")))
        << program;
  }
}

TEST(ShellInTheTree, RefusesEachShebangOfALineAndThoseAfterTheFilesOwn) {
  EXPECT_THAT(TextsOfRealRules(ShellInTheTree(
                  "a.py", absl::StrCat("x = 1 #", "!/bin/sh #", "!/bin/sh"))),
              SizeIs(2));
  EXPECT_THAT(
      TextsOfRealRules(
          ShellInTheTree("a.sh", absl::StrCat(Shebang("/bin/bash"), "cat <<E\n",
                                              Shebang("/bin/sh"), "E\n"))),
      ElementsAre(StartsWith("a.sh:3: holds"), StartsWith("a.sh: is a shell")));
}

TEST(ShellInTheTree, PassesOverOtherPrograms) {
  for (std::string_view program :
       {"/usr/bin/env python3", "/usr/bin/tclsh", "/bin/shellcheck",
        "/bin/bashful", "/bin/sh-x"}) {
    EXPECT_THAT(TextsOfRealRules(ShellInTheTree(
                    "a.cc", absl::StrCat("a = ", Shebang(program)))),
                IsEmpty())
        << program;
  }
}

TEST(ShellInTheTree, PassesOverAFileThatQuotesAShebang) {
  for (std::string_view path : {"docs/x.md", "docs/q.jsonl", "docs/q.tsv"}) {
    EXPECT_THAT(TextsOfRealRules(ShellInTheTree(path, Shebang("/bin/sh"))),
                IsEmpty())
        << path;
  }
}

// No proof, and none tried: what is read is found by regular expressions, and
// crux-llvm has no stand-in for RE2.
TEST(ShellSleeps, RefusesEachSleepWithAnArgument) {
  EXPECT_THAT(TextsOfRealRules(ShellSleeps("a/x.sh",
                                           "sleep 1\n"
                                           "\tsleep 0.1\n"
                                           "sleep \"$n\"\n"
                                           "f() { sleep $n; }\n"
                                           "x && sleep 2\n")),
              ElementsAre(StartsWith("a/x.sh:1: waits by the clock"),
                          StartsWith("a/x.sh:2: "), StartsWith("a/x.sh:3: "),
                          StartsWith("a/x.sh:4: "), StartsWith("a/x.sh:5: ")));
}

// No proof, and none tried: what is read is found by regular expressions, and
// crux-llvm has no stand-in for RE2.
TEST(ShellSleeps, PassesOverTheWordAndComments) {
  EXPECT_THAT(TextsOfRealRules(ShellSleeps("a/x.sh",
                                           "echo hi # sleep 2\n"
                                           "sleeping 5\n"
                                           "  # sleep 5\n"
                                           "grep \"disk sleep)\" f\n"
                                           "require sleep sort\n")),
              IsEmpty());
}

TEST(PythonFrozen, RefusesAFile) {
  EXPECT_THAT(TextsOfRealRules(PythonFrozen("tools/b.py", "")),
              ElementsAre(AllOf(StartsWith("tools/b.py: is new Python"),
                                HasSubstr("fix: write it in C++"))));
}

TEST(PythonFrozen, RefusesATarget) {
  for (std::string_view call :
       {"py_binary(name = \"b\")", "py_library(srcs = [\"a.py\"], name = 'b')",
        "native.py_library(name = 'b')"}) {
    EXPECT_THAT(
        TextsOfRealRules(PythonFrozen("x/BUILD.bazel", call)),
        ElementsAre(AllOf(StartsWith("x/BUILD.bazel:1: adds Python, a "),
                          HasSubstr(" named b"))))
        << call;
  }
  EXPECT_THAT(TextsOfRealRules(PythonFrozen(
                  "x/d.bzl",
                  "def f(name, **k):\n    native.py_binary(name = name)\n"
                  "    py_library(**k)\n")),
              ElementsAre(StartsWith("x/d.bzl:2: adds Python, a py_binary;"),
                          StartsWith("x/d.bzl:3: adds Python, a py_library;")));
}

TEST(PythonFrozen, TakesATestTargetAndAComment) {
  EXPECT_THAT(TextsOfRealRules(PythonFrozen(
                  "BUILD", "py_test(name = 'b')\n# py_binary(name = 'c')\n")),
              IsEmpty());
}

TEST(PythonFrozen, RefusesAFileThatItCannotRead) {
  EXPECT_THAT(
      TextsOfRealRules(PythonFrozen("BUILD.bazel", "x = (\npy_binary()\n")),
      ElementsAre(StartsWith("BUILD.bazel: does not parse, so its targets")));
}

TEST(MayAddPython, KnowsPythonAndTheFilesOfBazel) {
  for (std::string_view path : {"a.py", "a/BUILD", "BUILD.bazel", "a.bzl"}) {
    EXPECT_TRUE(MayAddPython(path)) << path;
  }
  EXPECT_FALSE(MayAddPython("a.cc"));
}

}  // namespace
}  // namespace groundrules
