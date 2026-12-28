// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/code_checks.h"

#include <string>
#include <string_view>

#include "absl/algorithm/container.h"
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
using ::testing::StartsWith;

TEST(AbslStdAliases, RefusesEachAliasInCode) {
  for (std::string_view text :
       {"absl::string_view f();", "absl::optional<int> g;",
        "auto x = absl::nullopt;", "using V = absl::variant<int>;",
        "absl::bad_optional_access e;"}) {
    EXPECT_THAT(TextsOfRealRules(AbslStdAliases("a/x.cc", text)),
                ElementsAre(AllOf(StartsWith("a/x.cc:1: "),
                                  HasSubstr("write the std name"))))
        << text;
  }
}

TEST(AbslStdAliases, PassesOverOtherNames) {
  EXPECT_THAT(TextsOfRealRules(AbslStdAliases("a/x.cc",
                                              R"src(// absl::string_view
const char *k = "absl::optional";
std::string_view f(std::optional<int>);
absl::Span<const int> s; absl::StatusOr<int> o;
)src")),
              IsEmpty());
}

TEST(AbslPrefixedStatusMacros, RefusesEachLineThatUsesOne) {
  EXPECT_THAT(TextsOfRealRules(AbslPrefixedStatusMacros(
                  "a/x.cc",
                  "// ABSL_RETURN_IF_ERROR(x) in a comment only.\n"
                  "  ABSL_RETURN_IF_ERROR(g());\n"
                  "  ABSL_ASSIGN_OR_RETURN(int x, g());\n"
                  "  RETURN_IF_ERROR(g());\n")),
              ElementsAre(AllOf(StartsWith("a/x.cc:2: "),
                                HasSubstr("(ABSL_RETURN_IF_ERROR)")),
                          AllOf(StartsWith("a/x.cc:3: "),
                                HasSubstr("(ABSL_ASSIGN_OR_RETURN)"))));
}

TEST(DebugLogging, RefusesEachMacroInCode) {
  for (std::string_view call :
       {"DLOG(INFO) << 1;", "DVLOG(2) << 1;", "DCHECK(x);", "DCHECK_EQ(a, b);",
        "DPLOG(ERROR) << 1;", "DLOG_IF(INFO, x) << 1;", "ABSL_DCHECK(x);"}) {
    EXPECT_THAT(TextsOfRealRules(DebugLogging(
                    "a/x.cc", absl::StrCat("void f() {\n  ", call, "\n}\n"))),
                ElementsAre(StartsWith("a/x.cc:2: uses a debug-only")))
        << call;
  }
}

TEST(DebugLogging, PassesOverCommentsStringsAndOtherNames) {
  EXPECT_THAT(TextsOfRealRules(DebugLogging("a/x.cc",
                                            R"src(// DLOG(INFO) is not used
const char *k = "DCHECK(x)";
void f() { MYDCHECK(x); LOG(INFO) << 1; CHECK(x); VLOG(1); }
)src")),
              IsEmpty());
}

TEST(FixedArrays, RefusesALocalBufferSizedOnce) {
  for (std::string_view line :
       {"  std::vector<int> v(n);", R"(  std::string s(n, '\0');)",
        "  std::vector<int> v(Size(a, b));"}) {
    EXPECT_THAT(
        TextsOfRealRules(FixedArrays("a/m.cc", absl::StrCat("{\n", line))),
        ElementsAre(
            AllOf(StartsWith("a/m.cc:2: "), HasSubstr("absl::FixedArray"))))
        << line;
  }
}

TEST(FixedArrays, PassesOverOtherDeclarations) {
  EXPECT_THAT(TextsOfRealRules(FixedArrays("a/o.cc",
                                           R"src(
std::vector<int> AtNamespaceScope(int n);
void f(const std::vector<int>& a) {
  std::vector<int> v(a.begin(), a.end());
  std::vector<int> w{a.size()};
  std::vector<int> x = a;
  std::string s(3, 'x');
  // std::vector<int> v(n);
}
class Rows {
  std::vector<int> Of(const int& root);
};
)src")),
              IsEmpty());
}

TEST(NodiscardOnStatus, RefusesItOnAStatusAndNotOnADescriptor) {
  EXPECT_THAT(TextsOfRealRules(NodiscardOnStatus(
                  "a/nd.h",
                  "[[nodiscard]] absl::Status Close(int fd);\n"
                  "[[nodiscard]] absl::StatusOr<int> Open();\n"
                  "[[nodiscard]] FileDescriptor Own();\n")),
              ElementsAre(StartsWith("a/nd.h:1: marks a function"),
                          StartsWith("a/nd.h:2: ")));
}

TEST(NodeHashWithoutReason, RefusesAUseWithNoWordOfTheKeys) {
  for (std::string_view above :
       {"#include \"absl/container/node_hash_map.h\"\n",
        "// A node map: Get returns a reference to a value.\n",
        "int x;  // the key\n",
        "// Each key is viewed by the others.\nint x;\n"}) {
    std::string text = absl::StrCat("\n", above, "absl::node_hash_set<int> a;");
    int line = static_cast<int>(absl::c_count(text, '\n')) + 1;
    EXPECT_THAT(TextsOfRealRules(NodeHashWithoutReason("a/x.cc", text)),
                ElementsAre(StartsWith(absl::StrCat("a/x.cc:", line, ": "))))
        << above;
  }
  EXPECT_THAT(TextsOfRealRules(NodeHashWithoutReason(
                  "a/x.cc", "absl::node_hash_map<int, int> a;  // by id\n")),
              ElementsAre(StartsWith("a/x.cc:1: ")));
}

TEST(NodeHashWithoutReason, PassesAUseThatSaysWhy) {
  for (std::string_view text :
       {"// The keys stay put too: a view of each is held\n"
        "// by the index.\n"
        "absl::node_hash_map<std::string, int> a;\n"
        "absl::node_hash_map<std::string, int> b;\n",
        "absl::node_hash_map<int, int> b;  // keys are viewed\n",
        "/* A key is\n   kept by address. */\n"
        "absl::node_hash_set<int> c;\n"}) {
    EXPECT_THAT(TextsOfRealRules(NodeHashWithoutReason("a/x.cc", text)),
                IsEmpty())
        << text;
  }
}

TEST(NodeHashWithoutReason, PassesOverWhatIsNoUse) {
  EXPECT_THAT(TextsOfRealRules(NodeHashWithoutReason(
                  "a/x.cc",
                  "// absl::node_hash_map<int, int> is not used\n"
                  "const char *s = \"absl::node_hash_set<int>\";\n")),
              IsEmpty());
}

TEST(UnsafeBufferPragma, RefusesItInCode) {
  EXPECT_THAT(TextsOfRealRules(UnsafeBufferPragma(
                  "a/x.c",
                  "// a #pragma clang unsafe_buffer_usage begin\n"
                  "#pragma clang unsafe_buffer_usage begin\n"
                  "#pragma clang diagnostic push\n")),
              ElementsAre(AllOf(StartsWith("a/x.c:2: "), HasSubstr("SpanOf"))));
}

}  // namespace
}  // namespace groundrules
