// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Notices that SQLite changed the rules that database_log.tla has from it.
//
// No proof, and none tried: that the model says what this text says is the
// judgement of who read both. All that a program can see is another text.
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "absl/crc/crc32c.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/test_argument.h"
#include "bedrock/whole_file.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

struct Rule {
  std::string_view begin;
  std::string_view end;
  // The CRC32C of the text from `begin` through `end`.
  uint32_t checksum;
};

constexpr std::string_view kEndOfLine = "\n";
constexpr std::string_view kEndOfFunction = "\n}\n";

// As read at SQLite 3.53.4, with the patches of third_party/sqlite.
constexpr Rule kRules[] = {
    {.begin = "#define SQLITE_SHM_NLOCK ",
     .end = kEndOfLine,
     .checksum = 1162657865},
    {.begin = "#define WAL_NREADER ",
     .end = kEndOfLine,
     .checksum = 2885144394},
    {.begin = "static int walCheckpoint(",
     .end = kEndOfFunction,
     .checksum = 2361248789},
    {.begin = "static void walRestartHdr(",
     .end = kEndOfFunction,
     .checksum = 13665925},
    {.begin = "static int walRestartLog(",
     .end = kEndOfFunction,
     .checksum = 2776226096},
    {.begin = "static int walTryBeginRead(",
     .end = kEndOfFunction,
     .checksum = 1054420824},
};

TEST(DatabaseLogSourceTest, TheModelHasTheRulesOfThisSqlite) {
  ASSERT_OK_AND_ASSIGN(std::string source,
                       ReadFileToString(TestArgumentPath("sqlite")));
  for (const Rule &rule : kRules) {
    SCOPED_TRACE(rule.begin);
    size_t begin = source.find(rule.begin);
    ASSERT_NE(begin, std::string::npos);
    EXPECT_EQ(source.find(rule.begin, begin + 1), std::string::npos);
    size_t end = source.find(rule.end, begin);
    ASSERT_NE(end, std::string::npos);
    std::string_view text =
        std::string_view(source).substr(begin, end + rule.end.size() - begin);
    EXPECT_EQ(static_cast<uint32_t>(absl::ComputeCrc32c(text)), rule.checksum)
        << "SQLite changed this. Compare it with formal/database_log.tla, "
           "correct the model, and then put the new checksum here.";
  }
}

}  // namespace
}  // namespace bedrock
