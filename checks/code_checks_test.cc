// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/code_checks.h"

#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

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
using ::testing::SizeIs;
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

// No proof, and none tried: what is read is found by regular expressions, and
// crux-llvm has no stand-in for RE2.
TEST(ErrnoOutsideWrappers, RefusesEachLineOfCodeThatUsesIt) {
  EXPECT_THAT(TextsOfRealRules(
                  ErrnoOutsideWrappers("a/x.cc",
                                       "#include <asm-generic/errno.h>\n"
                                       "#include <asm-generic/errno-base.h>\n"
                                       "// errno is read\n"
                                       "const char *k = \"errno\";\n"
                                       "int ioctl_errno = errno_name;\n"
                                       "int f() { return errno; }\n"
                                       "void g() { errno = 0; }\n")),
              ElementsAre(StartsWith("a/x.cc:6: uses errno"),
                          StartsWith("a/x.cc:7: uses errno")));
}

// No proof, and none tried: what is read is found by regular expressions, and
// crux-llvm has no stand-in for RE2.
TEST(ErrnoOutsideWrappers, KnowsTheWrappersFromTheirTests) {
  struct File {
    std::string_view path;
    size_t refusals;
  };
  for (const File &file : std::to_array<File>({
           {.path = "bedrock/syscalls.cc", .refusals = 0},
           {.path = "bedrock/syscalls_process.h", .refusals = 0},
           {.path = "bedrock/backing_syscalls.cc", .refusals = 0},
           {.path = "bedrock/testonly/syscalls_extra.cc", .refusals = 0},
           {.path = "bedrock/syscalls_test.cc", .refusals = 1},
           {.path = "bedrock/raw_syscalls.cc", .refusals = 1},
           {.path = "bedrock/syscalls_proof/a.cc", .refusals = 1},
       })) {
    EXPECT_THAT(
        TextsOfRealRules(ErrnoOutsideWrappers(file.path, "return errno;")),
        SizeIs(file.refusals))
        << file.path;
  }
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

// These are tests because RE2 and the reader of comments do all the work, on
// text of any length, and no proof here runs either.
TEST(SharedOwnershipWithoutReason, RefusesEachUseThatDoesNotSayWhy) {
  for (std::string_view use :
       {"std::shared_ptr<Node> a;", "void F(const std::shared_ptr<Node> &a);",
        "auto a = std::make_shared<Node>();",
        "auto a = std::make_shared_for_overwrite<int[]>(3);",
        "auto a = std::allocate_shared<Node>(b);",
        "std::vector<std::shared_ptr<const Bytes>> a;",
        "class A : public std::enable_shared_from_this<A> {",
        "using A = std::shared_ptr<Node>;  // a node"}) {
    EXPECT_THAT(TextsOfRealRules(SharedOwnershipWithoutReason(
                    "a/x.cc", absl::StrCat("// Holds a node.\n", use, "\n"))),
                ElementsAre(AllOf(StartsWith("a/x.cc:2: "),
                                  HasSubstr("one owner"))))
        << use;
  }
}

TEST(SharedOwnershipWithoutReason, PassesAUseThatSaysWhy) {
  for (std::string_view text :
       {"// Shared: the kernel and each coroutine may end last.\n"
        "using HeldNode = std::shared_ptr<Node>;\n"
        "HeldNode a;\n",
        "/* It has two owners, as\n   either thread may end last. */\n"
        "std::shared_ptr<Node> a;\n"
        "std::shared_ptr<Node> b;\n",
        "auto a = std::make_shared<A>();  // the owners are both callbacks\n"}) {
    EXPECT_THAT(TextsOfRealRules(SharedOwnershipWithoutReason("a/x.cc", text)),
                IsEmpty())
        << text;
  }
}

TEST(SharedOwnershipWithoutReason, PassesOverWhatOwnsNothingTogether) {
  EXPECT_THAT(TextsOfRealRules(SharedOwnershipWithoutReason(
                  "a/x.cc",
                  "// std::shared_ptr<int> is not used\n"
                  "const char *s = \"std::shared_ptr<int>\";\n"
                  "std::unique_ptr<int> a;\n"
                  "std::weak_ptr<int> b;\n")),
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

// No proof, and none tried: what is read is found by regular expressions, and
// crux-llvm has no stand-in for RE2.
TEST(EnvironmentVariables, RefusesEachWayToReadOrChangeOne) {
  struct Case {
    std::string_view path;
    std::string_view line;
    std::string_view named;
  };
  for (const Case &use : std::vector<Case>{
           {.path = "a/x.cc",
            .line = "const char *v = std::getenv(name);",
            .named = "(getenv)"},
           {.path = "a/x_test.cc",
            .line = "v = syscalls::getenv(name);",
            .named = "(getenv)"},
           {.path = "a/x.h",
            .line = "v = secure_getenv(name);",
            .named = "(secure_getenv)"},
           {.path = "third_party/a/x.c",
            .line = "setenv(name, value, 1);",
            .named = "(setenv)"},
           {.path = "a/x.cc",
            .line = "syscalls::unsetenv(name);",
            .named = "(unsetenv)"},
           {.path = "a/x.cc", .line = "putenv(entry);", .named = "(putenv)"},
           {.path = "a/x.cc", .line = "clearenv();", .named = "(clearenv)"},
           {.path = "a/x.cc",
            .line = "char **all = ::environ;",
            .named = "(environ)"},
           {.path = "a/x.cc",
            .line = "char **all = __environ;",
            .named = "(__environ)"},
           {.path = "a/x.cc",
            .line = "auto all = ReadEnvironment();",
            .named = "(ReadEnvironment)"},
           {.path = "a/x.cc",
            .line = "EnvironmentEntries();",
            .named = "(EnvironmentEntries)"},
           {.path = "a/x.cc",
            .line = "CallersEnvironment();",
            .named = "(CallersEnvironment)"},
           {.path = "a/x.cc",
            .line = "EnvironmentOfThisProcess();",
            .named = "(EnvironmentOfThisProcess)"},
           {.path = "a/x.cc",
            .line = "ReadFile(\"/proc/self/"
                    "environ\");",
            .named = "(/proc/self/"
                     "environ)"},
           {.path = "a/x.cc",
            .line = "ReadFile(\"/proc/1/"
                    "environ\");",
            .named = "(/proc/1/"
                     "environ)"},
           {.path = "a/x.cc",
            .line = "int main(int argc, char **argv, char **envp) {",
            .named = "(main's third parameter)"},
           {.path = "a/x.cc",
            .line = "int main(int argc, char **argv,\n         char **e) {",
            .named = "(main's third parameter)"},
           {.path = "a/x.cc",
            .line = "RequiredVariable(\"TABLE\");",
            .named = "(TABLE)"},
           {.path = "a/x.cc",
            .line = "environment[\"TABLE\"];",
            .named = "(TABLE)"},
           {.path = "a/x.cc",
            .line = "env_->Get(\"DCFS_A1\");",
            .named = "(DCFS_A1)"},
           {.path = "a/x.cc",
            .line = "ValueOf(environment, \"WORK\");",
            .named = "(WORK)"},
           {.path = "a/x.py",
            .line = "path = os.environ[\"TABLE\"]",
            .named = "(TABLE)"},
           {.path = "a/x.py",
            .line = "path = os.getenv(name)",
            .named = "(os.getenv)"},
           {.path = "a/x.py",
            .line = "from os import environ",
            .named = "(from os import environ)"},
           {.path = "a/x.cc",
            .line = "FileOr(env, \"TABLE\", other);",
            .named = "(TABLE)"},
           {.path = "a/x.bzl",
            .line = "path = rctx.os.environ.get(\"TABLE\")",
            .named = "(TABLE)"},
           {.path = "a/x.bzl",
            .line = "path = rctx.getenv(name)",
            .named = "(rctx.getenv)"},
           {.path = "a/x.cc",
            .line = "Both(env[\"PATH\"], "
                    "env[\"TABLE\"]);",
            .named = "(TABLE)"},
           {.path = "a/x.cc",
            .line = "getenv(\"TEST_TREE\");",
            .named = "(TEST_TREE)"}}) {
    EXPECT_THAT(TextsOfRealRules(EnvironmentVariables(
                    use.path, absl::StrCat("\n", use.line, "\n"))),
                ElementsAre(AllOf(StartsWith(absl::StrCat(use.path, ":2: ")),
                                  HasSubstr(use.named))))
        << use.line;
  }
}

// No proof, and none tried: what is read is found by regular expressions, and
// crux-llvm has no stand-in for RE2.
TEST(EnvironmentVariables, PassesAChildsAndWhatThirdPartyCodeNeeds) {
  EXPECT_THAT(TextsOfRealRules(EnvironmentVariables("a/x.cc", R"src(
// getenv(3) in a comment
const char *k = "getenv";
absl::Status execve(std::string_view path, std::span<const std::string> envp);
RunProgram(path, argv, Capture::kStdout, {.environment = {{"PATH", path}}});
int main(int argc, char **argv) {
int domain(int a, int b, int c);
env = env.With("PATH", path);
environment["TABLE"] = path;
ExpectNotStarted(environment, "PERMISSION_DENIED");
EXPECT_EQ(verdict, "FAIL");
v = syscalls::getenv("SQLITE_TMPDIR").value_or("");
syscalls::setenv("PATH", path, true);
work = RequiredVariable("TEST_TMPDIR");
Both(env["GTEST_FILTER"], env["LLVM_PROFILE_FILE"]);
)src")),
              IsEmpty());
  EXPECT_THAT(TextsOfRealRules(EnvironmentVariables(
                  "a/BUILD.bazel", "# os.environ\nenv = {\"A\": \"b\"},\n")),
              IsEmpty());
  EXPECT_THAT(TextsOfRealRules(EnvironmentVariables(
                  "a/x.py", "os.environ['PATH'] = os.environ['HOME']\n")),
              IsEmpty());
}

TEST(UnseededRandom, RefusesAGeneratorMadeWithoutASeed) {
  for (std::string_view line :
       {"absl::BitGen rng;", "absl::BitGen rng{};", "absl::InsecureBitGen rng;",
        "auto g = absl::BitGen();", "std::random_device rd;",
        "getrandom(buf, 8, 0);"}) {
    for (std::string_view path : {"dcfs/x_test.cc", "tools/base/x.c"}) {
      EXPECT_THAT(TextsOfRealRules(UnseededRandom(
                      path, absl::StrCat("void f() {\n  ", line, "\n}"))),
                  ElementsAre(AllOf(StartsWith(absl::StrCat(path, ":2: ")),
                                    HasSubstr("seed"))))
          << line;
    }
  }
}

TEST(UnseededRandom, PassesASeededGeneratorAndItsKin) {
  EXPECT_THAT(TextsOfRealRules(UnseededRandom("dcfs/x_test.cc",
                                              R"src(
absl::BitGen a{std::seed_seq{4, 10}};
absl::BitGen b = SeededBitGen();
absl::BitGen c(std::seed_seq{1});
absl::BitGenRef ref = a;
inline absl::BitGen SeededBitGen() { return absl::BitGen(s); }
void f(absl::BitGen &gen, absl::BitGen *other);
std::mt19937 fixed_by_default;
// absl::BitGen rng; in a comment
const char *k = "absl::BitGen rng;";
)src")),
              IsEmpty());
}

TEST(UnseededRandom, RefusesAReadOfARandomSource) {
  for (std::string_view line : {"dd if=/dev/urandom of=/src/x bs=1M count=4",
                                "head -c 8 /dev/random >/tmp/x",
                                "id=$(cat /proc/sys/kernel/random/uuid)",
                                "awk 'BEGIN { srand(); print rand() }'"}) {
    EXPECT_THAT(
        TextsOfRealRules(UnseededRandom(
            "test/qemu/guest/x.sh", absl::StrCat("echo start\n", line, "\n"))),
        ElementsAre(AllOf(StartsWith("test/qemu/guest/x.sh:2: "),
                          HasSubstr("seedfile"))))
        << line;
  }
  EXPECT_THAT(TextsOfRealRules(UnseededRandom(
                  "dcfs/x.cc", R"(int fd = open("/dev/urandom", O_RDONLY);)")),
              SizeIs(1));
}

TEST(UnseededRandom, PassesOverCommentsAndASeededAwk) {
  EXPECT_THAT(TextsOfRealRules(
                  UnseededRandom("test/x.sh",
                                 "# /dev/urandom is not read here\n"
                                 "true # nor /dev/urandom here\n"
                                 "awk 'BEGIN { srand(7); print rand() }'\n")),
              IsEmpty());
  EXPECT_THAT(TextsOfRealRules(UnseededRandom(
                  "tools/base/x.c",
                  "// reads /dev/urandom\n/* reads /dev/urandom */\n"
                  " * and /dev/urandom\n")),
              IsEmpty());
}

}  // namespace
}  // namespace groundrules
