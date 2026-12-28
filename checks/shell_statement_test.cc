// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, and none tried: the function matches regular expressions, for which
// crux has no stand-in.
#include "checks/shell_statement.h"

#include <string_view>

#include "gtest/gtest.h"

namespace groundrules {
namespace {

TEST(IsOneShellStatement, AcceptsOne) {
  for (std::string_view shell :
       {"git add .", R"sh(echo "a=$(date +%s)" >>"$OUTPUT")sh",
        "a --b \\\n  --c\n", "(a)", "a)", "jq '.a | .b; .c'",
        R"sh(echo "a; b | c && it's")sh", R"sh(echo a\;b)sh",
        R"sh(echo "\";")sh", "a 2>&1",
        R"sh(echo "$(dirname "$A")" "${b}")sh"}) {
    EXPECT_TRUE(IsOneShellStatement(shell)) << shell;
  }
}

TEST(IsOneShellStatement, RefusesSeveral) {
  for (std::string_view shell :
       {"a\nb", "a; b", "a && b", "a || true", "a | b", "a & b", "& b",
        R"sh(echo "a=$(b | c)")sh", R"sh(echo "$(a)" | b)sh", "echo $(a) | b",
        "echo 'a' | b", R"sh(echo "`a; b`")sh", "echo `a`", "echo 'a; b"}) {
    EXPECT_FALSE(IsOneShellStatement(shell)) << shell;
  }
}

}  // namespace
}  // namespace groundrules
