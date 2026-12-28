// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What toolchain_probe prints of a compiler, and its exit status. This program
// is the compiler and the tools too, by links of their names.
//
// No proof, and none tried: the program runs others, which no prover here can.
#include <cstddef>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/container/flat_hash_map.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_replace.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/span_of.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "tools/script_test.h"

namespace dcfs {
namespace {

using ::absl_testing::IsOk;
using ::testing::EndsWith;
using ::testing::HasSubstr;
using ::testing::StartsWith;

// The compiler that fails, whatever it is asked.
constexpr std::string_view kBrokenCompiler = "broken_cc";

class ToolchainProbeMainTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ASSERT_OK_AND_ASSIGN(root_, ScriptNewDirectory("toolchain"));
    ASSERT_OK_AND_ASSIGN(std::string self,
                         syscalls::readlink("/proc/self/exe"));
    for (std::string_view name : {"cc", "broken_cc", "ld", "nm"}) {
      ASSERT_THAT(syscalls::symlink(self, In(name)), IsOk());
    }
    ASSERT_THAT(ScriptWriteFile(In("lib/libz.so"), ""), IsOk());
    ASSERT_THAT(ScriptWriteFile(In("bin/clang"), ""), IsOk());
  }

  std::string In(std::string_view name) const {
    return absl::StrCat(root_, "/", name);
  }

  // The probe of `compiler` and two tools; the one named without a directory
  // is beside the archiver.
  absl::StatusOr<ScriptOutcome> Probe(std::string_view compiler,
                                      std::string_view library) {
    return RunScript("tools/toolchain/toolchain_probe",
                     {In(compiler), In("ar"), In(library), In("bin/clang"),
                      In("probe.c"), In("probe"), "ld", In("nm")});
  }

  std::string root_;
};

TEST_F(ToolchainProbeMainTest, PrintsWhatTheToolchainReads) {
  ASSERT_OK_AND_ASSIGN(ScriptOutcome run, Probe("cc", "lib/libz.so"));
  EXPECT_EQ(run.exit_code, 0);
  ASSERT_OK_AND_ASSIGN(std::string real_root, syscalls::realpath(root_));
  ASSERT_OK_AND_ASSIGN(std::string self, syscalls::readlink("/proc/self/exe"));
  std::string output = absl::StrReplaceAll(
      run.output, {{self, "SELF"}, {real_root, "ROOT"}, {root_, "ROOT"}});
  // The machine's loader writes its own log between the lines of the tools.
  EXPECT_THAT(
      output,
      StartsWith("== version\nCC=ROOT/cc\nversion 1\n"
                 "== include\n /include\n"
                 "== files\nlibc.a=/lib/libc.a\nlibm.a=/lib/libm.a\n"
                 "crt1.o=/lib/crt1.o\ncrti.o=/lib/crti.o\ncrtn.o=/lib/crtn.o\n"
                 "== config\n/clang.cfg\n"
                 "== roots\nlib_real=ROOT/lib\nbin_real=ROOT/bin\n"
                 "== tools\nclang rc=0\nld rc=0\nnm rc=0\n"
                 "== linker\n"));
  std::pair<std::string_view, std::string_view> linker_and_loaded =
      absl::StrSplit(output, "\n== loaded\n");
  EXPECT_THAT(linker_and_loaded.first,
              HasSubstr("\ncalling init: ROOT/cc\nreal: SELF\n"));
  for (std::string_view tool : {"ld", "nm"}) {
    EXPECT_THAT(linker_and_loaded.second,
                HasSubstr(absl::StrCat("\ncalling init: ROOT/", tool,
                                       "\nreal: SELF\n"
                                       "initialize program: /gone\nreal: \n")));
  }
  EXPECT_THAT(output, EndsWith("\n== link\nLINK-OK\n== end\n"));
}

TEST_F(ToolchainProbeMainTest, ALinkThatFailedIsRecorded) {
  ASSERT_OK_AND_ASSIGN(ScriptOutcome run,
                       Probe(kBrokenCompiler, "lib/libz.so"));
  EXPECT_EQ(run.exit_code, 0);
  EXPECT_THAT(run.output, HasSubstr("== tools\nclang rc=256\n"));
  EXPECT_THAT(run.output, HasSubstr("== link\n== end\n"));
}

TEST_F(ToolchainProbeMainTest, NoProbeExitsOne) {
  ASSERT_OK_AND_ASSIGN(ScriptOutcome no_library, Probe("cc", "lib/gone.so"));
  EXPECT_EQ(no_library.exit_code, 1);
  EXPECT_THAT(no_library.output, HasSubstr("toolchain_probe: NOT_FOUND"));
  ASSERT_THAT(syscalls::unlink(In("bin/clang")), IsOk());
  ASSERT_OK_AND_ASSIGN(ScriptOutcome no_clang, Probe("cc", "lib/libz.so"));
  EXPECT_EQ(no_clang.exit_code, 1);
  EXPECT_THAT(no_clang.output, HasSubstr("toolchain_probe: NOT_FOUND"));
  ASSERT_OK_AND_ASSIGN(ScriptOutcome no_tool,
                       RunScript("tools/toolchain/toolchain_probe", {"a"}));
  EXPECT_EQ(no_tool.exit_code, 1);
  EXPECT_THAT(no_tool.output, HasSubstr("usage: CC AR"));
}

// What this program does as the compiler, or a tool, that `argv` starts: it
// answers an argument with a text.
int FakeTool(const std::vector<std::string> &argv) {
  const std::string &self = argv.front();
  if (self.ends_with(kBrokenCompiler)) return 1;
  // Only a run under LD_DEBUG says what it loads.
  bool logged = ScriptEnv("LD_DEBUG") == "libs";
  std::string loads = absl::StrCat("calling init: ", self, "\n");
  absl::flat_hash_map<std::string, std::string> answers = {
      {"-E",
       "said before\n#include <...> search starts here:\n /include\n"
       "End of search list.\nsaid after\n"},
      {"-fsyntax-only", "Configuration file: /clang.cfg\nTarget: x\n"},
      {"--version", logged ? absl::StrCat(loads, "initialize program: /gone\n")
                           : "version 1\n"},
      {"-o", logged ? loads : ""}};
  for (std::string_view argument : argv) {
    auto answer = answers.find(argument);
    if (answer != answers.end()) absl::PrintF("%s", answer->second);
    if (absl::ConsumePrefix(&argument, "-print-file-name=")) {
      absl::PrintF("/lib/%s\n", argument);
    }
    if (argument == "-o" && !ScriptWriteFile(argv.back(), "").ok()) return 1;
  }
  return 0;
}

}  // namespace
}  // namespace dcfs

// The standard library throws only on allocation failure, which this test does
// not handle (no catch).
// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc escapes.
int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  // The one place argv gets a length (bedrock/span_of.h).
  std::span<char *absl_nonnull> argv_span =
      dcfs::SpanOf(argv, static_cast<size_t>(argc));
  if (!absl::EndsWith(argv_span[0], "toolchain_probe_main_test")) {
    return dcfs::FakeTool({argv_span.begin(), argv_span.end()});
  }
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
