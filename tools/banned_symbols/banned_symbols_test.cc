// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The test of banned_symbols_test.bzl. That it can fail is
// banned_symbols_engine_test.cc's.
#include "tools/banned_symbols/banned_symbols.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/whole_file.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "tools/script_test.h"
#include "weakens/process_runner.h"

namespace bedrock {
namespace {

using ::testing::IsEmpty;

std::vector<std::string> SplitList(std::string_view text, char separator) {
  return absl::StrSplit(text, separator, absl::SkipWhitespace());
}

class BannedSymbolsTest : public testing::Test {
 protected:
  void SetUp() override {
    // The project may have no list of its own.
    deny_list_.file = "the `deny_list` of the test";
    for (const std::string &file :
         SplitList(::dcfs::ScriptEnv("DENY_LIST"), ' ')) {
      ASSERT_OK_AND_ASSIGN(std::string text, ReadFileToString(file));
      ASSERT_OK_AND_ASSIGN(deny_list_, ParseDenyList(file, text));
    }
    for (const std::string &shared :
         SplitList(::dcfs::ScriptEnv("SHARED_LISTS"), ' ')) {
      ASSERT_OK_AND_ASSIGN(std::string text, ReadFileToString(shared));
      ASSERT_OK_AND_ASSIGN(DenyList list, ParseDenyList(shared, text));
      AddSharedList(std::move(list), deny_list_);
    }
  }

  groundrules::ProcessRunner runner_{""};
  ObjectTools tools_ = {.nm = ::dcfs::ScriptEnv("NM"),
                        .objdump = ::dcfs::ScriptEnv("OBJDUMP"),
                        .readobj = ::dcfs::ScriptEnv("READOBJ")};
  DenyList deny_list_;
};

TEST_F(BannedSymbolsTest, TheProgramReferencesNoneAndEveryLineIsUsed) {
  ASSERT_OK_AND_ASSIGN(std::string objects,
                       ReadFileToString(::dcfs::ScriptEnv("BINARY_OBJECTS")));
  ASSERT_OK_AND_ASSIGN(
      SymbolReport report,
      CheckBannedSymbols(runner_, tools_, ::dcfs::ScriptEnv("BINARY"),
                         SplitList(objects, '\n'), deny_list_));
  EXPECT_THAT(report.problems, IsEmpty());
  for (size_t i = 0; i < deny_list_.allows.size(); ++i) {
    // A line that covers nothing would let a later reference pass.
    const AllowLine &line = deny_list_.allows[i];
    EXPECT_TRUE(line.shared || report.used.contains(i))
        << "allow " << line.origin << " " << line.symbol
        << (line.via.has_value() ? absl::StrCat(" via ", *line.via) : "")
        << " covers nothing; fix: delete it from " << deny_list_.file;
  }
}

TEST_F(BannedSymbolsTest, EveryLinkInputThatIsNotScannedIsInAClass) {
  ASSERT_OK_AND_ASSIGN(
      std::vector<std::string> inputs,
      UnscannedInputs(runner_, tools_, ::dcfs::ScriptEnv("BINARY"),
                      SplitList(::dcfs::ScriptEnv("ARCHIVES"), ' ')));
  EXPECT_THAT(InputProblems(inputs, deny_list_), IsEmpty());
}

}  // namespace
}  // namespace bedrock
