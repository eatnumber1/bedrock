// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/agents/hook_json.h"

#include "gtest/gtest.h"

namespace bedrock {
namespace {

TEST(JsonStringTest, EscapesWhatAStringCannotHave) {
  EXPECT_EQ(JsonString("a\"\\\n\t"), R"("a\"\\\n\u0009")");
}

TEST(JsonStringTest, ATextThatIsNotUtf8KeepsItsAscii) {
  EXPECT_EQ(JsonString("caf\xc3\xa9"), "\"caf\xc3\xa9\"");
  EXPECT_EQ(JsonString("caf\xe9 x"), R"("caf? x")");
}

}  // namespace
}  // namespace bedrock
