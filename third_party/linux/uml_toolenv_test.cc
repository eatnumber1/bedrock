// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What a kernel build (UML's or a QEMU guest kernel's) may reach (linux.bzl):
// TOOLENV was written by an
// action with the actions' own PATH. `used TOOL PATH` lines: where each tool
// the build runs resolves to; `path DIR`: the entries of that PATH;
// `loaded EXE OBJECT`: what ld.so loaded for clang and ld.lld. All must be
// declared inputs (the LLVM's under external/, the Debian wrappers of
// third_party/debian), the C library among them. `absent TOOL
// found|absent`: a tool the build must not reach. `root PATH tree|machine`:
// whose file is at a path that programs name. `shebang #!LINE FILE`: the
// interpreter of each script the kernel could exec. A library missing from
// clang's inputs would load from the image's directories without a word.
#include <cstring>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "bedrock/testonly/test_argument.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace {

using ::bedrock::TestArgument;
using ::testing::IsEmpty;

// Whether the build puts /bin/sh, the tree's, on the PATH as `sh` (a link in
// a directory of its own: qemu_kernel.bzl, for the vdso Makefile of 6.12), the
// one tool and directory of the PATH that are not declared inputs. The UML
// build does not.
bool ShellByName() { return TestArgument("toolenv_sh") == "1"; }

// Whether a tool or PATH directory is a declared input: the pinned LLVM's, or
// a wrapper of the Debian trixie tools (third_party/debian), which are built
// in the exec configuration's bin directory.
bool IsToolDeclared(const std::string &line) {
  return (absl::StrContains(line, "/external/") &&
          absl::StrContains(line, "llvm_release")) ||
         absl::StrContains(line, "/bin/third_party/debian");
}

std::vector<std::string> Lines() {
  std::string path = TestArgument("toolenv");
  if (path.empty()) {
    ADD_FAILURE() << "TOOLENV is not set";
    return {};
  }
  std::ifstream in(path);
  EXPECT_TRUE(in) << path;
  std::vector<std::string> lines;
  for (std::string line; std::getline(in, line);) lines.push_back(line);
  return lines;
}

TEST(UmlToolenv, EveryToolTheBuildRunsIsADeclaredInput) {
  std::vector<std::string> undeclared;
  int used = 0;
  for (const std::string &line : Lines()) {
    if (!absl::StartsWith(line, "used ")) continue;
    ++used;
    if (ShellByName() && absl::StartsWith(line, "used sh ")) continue;
    if (!IsToolDeclared(line)) undeclared.push_back(line);
  }
  EXPECT_GT(used, 0);
  EXPECT_THAT(undeclared, IsEmpty());
}

TEST(UmlToolenv, ThePathHoldsOnlyDeclaredDirectories) {
  std::vector<std::string> outside;
  int entries = 0;
  for (const std::string &line : Lines()) {
    if (!absl::StartsWith(line, "path ")) continue;
    ++entries;
    if (ShellByName() && absl::EndsWith(line, "/shell")) continue;
    if (!IsToolDeclared(line)) outside.push_back(line);
  }
  EXPECT_GT(entries, 0);
  EXPECT_THAT(outside, IsEmpty());
}

TEST(UmlToolenv, EveryObjectClangAndLldLoadIsDeclared) {
  std::vector<std::string> outside;
  int loaded = 0;
  for (const std::string &line : Lines()) {
    if (!absl::StartsWith(line, "loaded ")) continue;
    ++loaded;
    std::string object = line.substr(line.rfind(' ') + 1);
    if (!absl::StrContains(object, "/external/")) outside.push_back(line);
  }
  EXPECT_GT(loaded, 0);
  EXPECT_THAT(outside, IsEmpty());
}

TEST(UmlToolenv, NoUndeclaredHostToolIsOnThePath) {
  std::vector<std::string> found;
  int checked = 0;
  for (const std::string &line : Lines()) {
    if (!absl::StartsWith(line, "absent ")) continue;
    ++checked;
    if (absl::EndsWith(line, " found")) found.push_back(line);
  }
  EXPECT_GT(checked, 0);
  EXPECT_THAT(found, IsEmpty());
}

// What make, kconfig and perl start, and a script's `#!` line, by its path.
TEST(UmlToolenv, TheShellsAreTheTrees) {
  std::vector<std::string> machines;
  int checked = 0;
  for (const std::string &line : Lines()) {
    if (!absl::StartsWith(line, "root ")) continue;
    ++checked;
    if (!absl::EndsWith(line, " tree")) machines.push_back(line);
  }
  EXPECT_GT(checked, 0);
  EXPECT_THAT(machines, IsEmpty());
}

// A script the kernel execs itself runs the interpreter its `#!` line names,
// by an absolute path the PATH above does not govern: `#!/usr/bin/perl` would
// be the tree's perl without its wrapper, and no test of `used` or `path` would
// see it.
// `#!/usr/bin/env NAME` is safe: env looks NAME up on the PATH, which holds
// only wrappers (the test above), so it finds the wrapper or nothing. The
// tree's /bin/sh and /bin/bash are the shells the actions run in. The build
// takes the execute permission off every other script (kernel_tree.h), so what
// is still executable must hold nothing else; a `#!` line that it did not
// understand (a space after the bang) is caught here too.
bool IsWrappedInterpreter(const std::string &shebang) {
  std::string_view line = shebang;
  line.remove_prefix(2);  // "#!"
  line = absl::StripLeadingAsciiWhitespace(line);
  std::string_view interpreter = line.substr(0, line.find(' '));
  return interpreter == "/usr/bin/env" || interpreter == "/bin/sh" ||
         interpreter == "/bin/bash";
}

TEST(UmlToolenv, EveryScriptTheKernelCouldExecRunsAWrapperOrTheTreesShell) {
  constexpr std::string_view kPrefix = "shebang ";
  std::vector<std::string> outside;
  int scripts = 0;
  for (const std::string &line : Lines()) {
    if (!absl::StartsWith(line, kPrefix)) continue;
    ++scripts;
    // The line is `shebang #!INTERPRETER [ARGS] FILE`: the file is the last
    // word.
    std::string shebang = line.substr(kPrefix.size());
    shebang = shebang.substr(0, shebang.rfind(' '));
    if (!IsWrappedInterpreter(shebang)) outside.push_back(line);
  }
  EXPECT_GT(scripts, 0);
  EXPECT_THAT(outside, IsEmpty());
}

}  // namespace
