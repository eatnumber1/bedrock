// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Runs the pinned clang-tidy with the plugin on small sources.
//
// No proof, and none tried: it runs clang, whose reading of the source is what
// the list is for.
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_replace.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/case_name.h"
#include "bedrock/testonly/test_argument.h"
#include "bedrock/whole_file.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "re2/re2.h"

namespace bedrock {
namespace {

using ::testing::StrEq;

struct Source {
  // source.cc, which may include ours.h and theirs.h.
  std::string_view text;
  // Without what was read, the places and the symbols.
  std::string_view written;
  std::string_view ours = "inline void Ours() {}\n";
};

// What the plugin writes of `source`. The library also has ours.h, absent.h,
// which the source does not include, and gone.h, which is not there.
absl::StatusOr<std::string> Written(const Source &source) {
  std::string directory = testing::TempDir();
  auto path = [&](std::string_view file) {
    return absl::StrCat(directory, "/", file);
  };
  RETURN_IF_ERROR(WriteStringToFile(path("source.cc"), source.text));
  RETURN_IF_ERROR(WriteStringToFile(path("ours.h"), source.ours));
  RETURN_IF_ERROR(WriteStringToFile(path("absent.h"), "void Absent();\n"));
  RETURN_IF_ERROR(WriteStringToFile(path("theirs.h"),
                                    "template <typename T>\n"
                                    "void Theirs(T t) { t.Call(); }\n"
                                    "using Their = decltype([] {});\n"));
  std::string program = TestArgument("clang_tidy");
  std::vector<std::string> argv = {
      program,
      "--quiet",
      absl::StrCat("--config={CheckOptions: {bedrock-definitions.Output: '",
                   path("out.txt"), "', bedrock-definitions.Files: \"",
                   path("source.cc"), "\\n", path("ours.h"), "\\n",
                   path("absent.h"), "\\n", path("gone.h"), "\"}}"),
      "--checks=-*,bedrock-definitions",
      absl::StrCat("--load=", TestArgument("plugin")),
      path("source.cc"),
      "--",
      "-std=c++23",
      "-nostdinc"};
  RETURN_IF_ERROR(RunProgram(program, argv, Capture::kOutput).status());
  ASSIGN_OR_RETURN(std::string written, ReadFileToString(path("out.txt")));
  return absl::StrReplaceAll(written, {{absl::StrCat(directory, "/"), ""}});
}

TEST(DefinitionsFormatTest, AFunctionHasItsPlaceAndItsSymbols) {
  ASSERT_OK_AND_ASSIGN(std::string written,
                       Written({.text = "#include \"ours.h\"\n"
                                        "#include \"theirs.h\"\n"
                                        "struct S { S(); };\n"
                                        "S::S() {}\n"}));
  RE2::GlobalReplace(&written, "(?m)^  body [0-9a-f]{16}$", "  body HASH");
  EXPECT_THAT(written, StrEq("read source.cc\n"
                             "read ours.h\n"
                             "function Ours()\n"
                             "  at ours.h:1\n"
                             "  body HASH\n"
                             "  symbol _Z4Oursv\n"
                             "function S::S()\n"
                             "  at source.cc:4\n"
                             "  body HASH\n"
                             "  symbol _ZN1SC2Ev\n"
                             "  symbol _ZN1SC1Ev\n"));
}

class DefinitionsTest : public testing::TestWithParam<NamedInput<Source>> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(DefinitionsTest, AreWritten) {
  ASSERT_OK_AND_ASSIGN(std::string written, Written(GetParam().input));
  RE2::GlobalReplace(&written, "(?m)^(read|  at|  body|  symbol) .*\n", "");
  EXPECT_THAT(written, StrEq(GetParam().input.written));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Functions, DefinitionsTest,
    testing::Values(
        NamedInput<Source>{"OverloadsAndOperators",
                           {"namespace n {\n"
                            "inline namespace lts_20260817 { struct S {}; }\n"
                            "void F(const int a, char *b, ...) {}\n"
                            "void F(const S &) {}\n"
                            "bool operator==(S, S) { return true; }\n"
                            "}\n",
                            "function n::F(int, char *, ...)\n"
                            "function n::F(const n::S &)\n"
                            "function n::operator==(n::S, n::S)\n"}},
        NamedInput<Source>{
            "Members",
            {"struct S {\n"
             "  S() = default;\n"
             "  S(const S &) = delete;\n"
             "  S(int) {}\n"
             "  virtual ~S();\n"
             "  virtual void Pure() = 0;\n"
             "  explicit operator bool() const & { return true; }\n"
             "  void V() volatile && {}\n"
             "  friend void Friend(S &) {}\n"
             "};\n"
             "S::~S() {}\n",
             "function S::S(int)\n"
             "function S::operator bool() const &\n"
             "function S::V() volatile &&\n"
             "function Friend(S &)\n"
             "function S::~S()\n"}},
        NamedInput<Source>{"ATemplateIsOneAndASpecializationAnother",
                           {"template <typename T> void F(T, int) {}\n"
                            "template <> void F(char, int) {}\n"
                            "template void F(long, int);\n"
                            "template <typename T> struct C { void M(T) {} };\n"
                            "template <> void C<int>::M(int) {}\n"
                            "template struct C<long>;\n"
                            "void Use() { F(1, 1); C<short>().M(1); }\n",
                            "function F(T, int)\n"
                            "  template\n"
                            "function F<char>(char, int)\n"
                            "function C::M(T)\n"
                            "  template\n"
                            "function C<int>::M(int)\n"
                            "function Use()\n"}},
        NamedInput<Source>{"WhatOtherFilesCannotSee",
                           {"static void F() {}\n"
                            "namespace { void G() {} }\n"
                            "void H() { struct Local { void M() {} }; }\n",
                            "function F() in source.cc\n"
                            "  private\n"
                            "function (anonymous namespace)::G() in source.cc\n"
                            "  private\n"
                            "function H()\n"
                            "function H()::Local::M() in source.cc\n"
                            "  private\n"}},
        NamedInput<Source>{
            "ThoseThatAMacroMakes",
            {"#define MAKE(name) void name##One() {} void name##Two() {}\n"
             "MAKE(F)\n",
             "function FOne()\n"
             "function FTwo()\n"}},
        NamedInput<Source>{
            "ACoroutine",
            {"namespace std {\n"
             "template <typename T, typename... A> struct coroutine_traits {\n"
             "  using promise_type = T::promise_type;\n"
             "};\n"
             "template <typename T = void> struct coroutine_handle {\n"
             "  static coroutine_handle from_address(void *) noexcept;\n"
             "};\n"
             "}\n"
             "struct Wait {\n"
             "  bool await_ready() noexcept;\n"
             "  void await_suspend(auto) noexcept;\n"
             "  void await_resume() noexcept;\n"
             "};\n"
             "struct Task { struct promise_type {\n"
             "  Task get_return_object();\n"
             "  Wait initial_suspend();\n"
             "  Wait final_suspend() noexcept;\n"
             "  void return_void();\n"
             "  void unhandled_exception();\n"
             "}; };\n"
             "Task F() { co_return; }\n",
             "function F()\n"}},
        NamedInput<Source>{"WhatRunsAndHasABody",
                           {"void Declared();\n"
                            "consteval int F() { return 1; }\n"
                            "constexpr int G() { return 1; }\n"
                            "extern \"C\" void H() {}\n"
                            "void Also() __attribute__((alias(\"H\")));\n"
                            "int I() {\n"
                            "  auto same = [](auto a) { return a; };\n"
                            "  return same(1);\n"
                            "}\n",
                            "function G()\n"
                            "function H()\n"
                            "function Also()\n"
                            "function I()\n"}}),
    CaseName());

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Names, DefinitionsTest,
    testing::Values(
        NamedInput<Source>{
            "TemplatesThatDifferInWhatTheyAskAlone",
            {"template <typename T> void F(T) requires(sizeof(T) > 4) {}\n"
             "template <typename T> requires requires(T t) {\n"
             "  t.M();\n"
             "} void F(T) {}\n"
             "template <typename T, typename = T::A> void F(T) {}\n"
             "template <int kNumber> void G() {}\n"
             "template <int kNumber> requires(kNumber > 1) void G() "
             "requires(kNumber < 9) {}\n",
             "function F(T) requires (sizeof(T) > 4)\n"
             "  template\n"
             "function F(T) requires requires (T t) { t.M(); }\n"
             "  template\n"
             "function F(T) of template <typename T, typename = T::A>\n"
             "  template\n"
             "function G() of template <int kNumber>\n"
             "  template\n"
             "function G() of template <int kNumber> requires (kNumber > 1) "
             "requires (kNumber < 9)\n"
             "  template\n"}},
        NamedInput<Source>{
            "ALambdaOfAVariable",
            {"int variable = [] { return 1; }();\n"
             "int two = [] { return 1; }() + [] { return 2; }();\n"
             "struct S { int member = [] { return 1; }(); };\n",
             "function a lambda of variable\n"
             "function a lambda of two\n"
             "function a lambda of S::member\n"}},
        NamedInput<Source>{"AFunctionWithoutANameIsRefused",
                           {"struct { void F() {} } unnamed;\n"
                            "void G(int (*f)() = [] { return 1; });\n"
                            "using Type = decltype([] {});\n"
                            "consteval auto H() { return [] {}; }\n",
                            "refused source.cc:1: a class without a name is in "
                            "that of (unnamed struct)::F() in source.cc\n"
                            "refused source.cc:2: neither a function of the "
                            "list nor a variable has this lambda\n"
                            "refused source.cc:3: neither a function of the "
                            "list nor a variable has this lambda\n"
                            "refused source.cc:4: neither a function of the "
                            "list nor a variable has this lambda\n"}},
        NamedInput<Source>{
            "TheSecondOfANameIsRefused",
            {"template <typename T> int F() { return 1; }\n"
             "template <typename T> long F() { return 1; }\n",
             "function F()\n"
             "  template\n"
             "refused source.cc:2: another function here has the name F()\n"}},
        NamedInput<Source>{"AFunctionInTwoFilesIsRefused",
                           {"void F()\n#include \"ours.h\"\n",
                            "function F()\n"
                            "refused source.cc:1: a part of it is in another "
                            "file\n",
                            "{}\n"}},
        NamedInput<Source>{"WhatDoesNotCompileIsRefused",
                           {"void F() { G(); }\n",
                            "refused: clang cannot read all of this\n"
                            "function F()\n"}}),
    CaseName());

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Uses, DefinitionsTest,
    testing::Values(
        NamedInput<Source>{"ACallIsByTheFunctionInTheSource",
                           {"static int F() { return 1; }\n"
                            "template <typename T> int G() { return F(); }\n"
                            "int H() { return G<int>() + G<char>(); }\n"
                            "int I() { return [] { return F(); }(); }\n",
                            "function F() in source.cc\n"
                            "  private\n"
                            "  called by G()\n"
                            "  called by I()\n"
                            "function G()\n"
                            "  template\n"
                            "function H()\n"
                            "function I()\n"}},
        NamedInput<Source>{
            "ACallWithoutItsNameIsOne",
            {"namespace {\n"
             "struct S {\n"
             "  S(int) {}\n"
             "  int operator+(int) { return 1; }\n"
             "  operator int() { return 1; }\n"
             "};\n"
             "template <typename T> int F(T) { return 1; }\n"
             "}\n"
             "template <typename T> int Any(T t) { return F(t); }\n"
             "int G() { S s = 1; int i = s; return s + Any(i); }\n",
             "function (anonymous namespace)::S::S(int) in source.cc\n"
             "  private\n"
             "  called by G()\n"
             "function (anonymous namespace)::S::operator+(int) in source.cc\n"
             "  private\n"
             "  called by G()\n"
             "function (anonymous namespace)::S::operator int() in source.cc\n"
             "  private\n"
             "  called by G()\n"
             "function (anonymous namespace)::F(T) in source.cc\n"
             "  template\n"
             "  private\n"
             "  called by Any(T)\n"
             "function Any(T)\n"
             "  template\n"
             "function G()\n"}},
        NamedInput<Source>{"AnAddress",
                           {"static void F() {}\n"
                            "static void Clean(int *) {}\n"
                            "auto G() { return &F; }\n"
                            "auto H() {\n"
                            "  struct Local { void M() {} };\n"
                            "  return &Local::M;\n"
                            "}\n"
                            "void I() { int i [[gnu::cleanup(Clean)]]; }\n",
                            "function F() in source.cc\n"
                            "  private\n"
                            "  address taken\n"
                            "function Clean(int *) in source.cc\n"
                            "  private\n"
                            "  address taken\n"
                            "function G()\n"
                            "function H()\n"
                            "function H()::Local::M() in source.cc\n"
                            "  private\n"
                            "  address taken\n"
                            "function I()\n"}},
        NamedInput<Source>{
            "ACallByNoFunctionOfTheLibrary",
            {"#include \"theirs.h\"\n"
             "namespace {\n"
             "struct Of { void Call() {} };\n"
             "int F() { return 1; }\n"
             "struct S { S(int) {} S(const S &) {} };\n"
             "struct T : S { using S::S; };\n"
             "}\n"
             "int variable = F();\n"
             "void G() { T t = 1; T same = t; Theirs(Of()); }\n",
             "function (anonymous namespace)::Of::Call() in source.cc\n"
             "  private\n"
             "  callers unknown: code that is in no function of the library "
             "calls it\n"
             "function (anonymous namespace)::F() in source.cc\n"
             "  private\n"
             "  callers unknown: code that is in no function of the library "
             "calls it\n"
             "function (anonymous namespace)::S::S(int) in source.cc\n"
             "  private\n"
             "  callers unknown: code that is in no function of the library "
             "calls it\n"
             "function (anonymous namespace)::S::S(const (anonymous "
             "namespace)::S &) in source.cc\n"
             "  private\n"
             "  callers unknown: code that is in no function of the library "
             "calls it\n"
             "function G()\n"}},
        NamedInput<Source>{
            "CallsThatClangDoesNotWriteDown",
            {"namespace {\n"
             "struct S {\n"
             "  virtual void V() {}\n"
             "  ~S() {}\n"
             "  void operator delete(void *) {}\n"
             "};\n"
             "[[gnu::constructor]] void First() {}\n"
             "[[gnu::destructor]] void Last() {}\n"
             "[[gnu::used]] void Assembly() {}\n"
             "void F() {}\n"
             "void *Resolve() { return nullptr; }\n"
             "}\n"
             "[[gnu::alias(\"_ZN12_GLOBAL__N_11FEv\")]] void G();\n"
             "[[gnu::ifunc(\"_ZN12_GLOBAL__N_17ResolveEv\")]] void H();\n"
             "int variable = (S().V(), 1);\n",
             "function (anonymous namespace)::S::V() in source.cc\n"
             "  private\n"
             "  callers unknown: it is virtual\n"
             "function (anonymous namespace)::S::~S() in source.cc\n"
             "  private\n"
             "  callers unknown: it is a destructor\n"
             "function (anonymous namespace)::S::operator delete(void *) in "
             "source.cc\n"
             "  private\n"
             "  callers unknown: it is an operator new or delete\n"
             "function (anonymous namespace)::First() in source.cc\n"
             "  private\n"
             "  callers unknown: it has an attribute for it\n"
             "function (anonymous namespace)::Last() in source.cc\n"
             "  private\n"
             "  callers unknown: it has an attribute for it\n"
             "function (anonymous namespace)::Assembly() in source.cc\n"
             "  private\n"
             "  callers unknown: it has an attribute for it\n"
             "function (anonymous namespace)::F() in source.cc\n"
             "  private\n"
             "  callers unknown: it has an alias\n"
             "function (anonymous namespace)::Resolve() in source.cc\n"
             "  private\n"
             "  callers unknown: it has an alias\n"
             "function G()\n"
             "function H()\n"}},
        NamedInput<Source>{
            "OfAGuaranteeIsRefused",
            {"#include \"ours.h\"\n"
             "using bedrock::Guarantee;\n"
             "void F() {\n"
             "  Guarantee<1>::A();\n"
             "  auto *b = Guarantee<1>::B;\n"
             "  other::Guarantee<1>::A();\n"
             "}\n"
             "auto *b = Guarantee<1>::B;\n",
             "function bedrock::Guarantee<1>::A()\n"
             "function bedrock::Guarantee<1>::B()\n"
             "function bedrock::Guarantee<1>::C()\n"
             "  guarantee lines 6-8\n"
             "function other::Guarantee<1>::A()\n"
             "function F()\n"
             "refused source.cc:4: nothing proves bedrock::Guarantee<1>::A(), "
             "which only a Guarantee may use; fix: move the code into a "
             "function "
             "of its own\n"
             "refused source.cc:5: nothing proves bedrock::Guarantee<1>::B(), "
             "which only a Guarantee may use; fix: move the code into a "
             "function "
             "of its own\n"
             "refused source.cc:8: nothing proves bedrock::Guarantee<1>::B(), "
             "which only a Guarantee may use; fix: move the code into a "
             "function "
             "of its own\n",
             "namespace bedrock {\n"
             "template <int> struct Guarantee;\n"
             "template <> struct Guarantee<1> {\n"
             "  static void A() {}\n"
             "  static void B() { A(); }\n"
             "  static void\n  C() {\n  }\n"
             "};\n"
             "}\n"
             "namespace other {\n"
             "template <int> struct Guarantee;\n"
             "template <> struct Guarantee<1> { static void A() {} };\n"
             "}\n"}},
        NamedInput<Source>{"InAHeaderAFriendOrAMacros",
                           {"#include \"ours.h\"\n"
                            "#define MAKE(name) static void name() {}\n"
                            "MAKE(F)\n"
                            "namespace { struct S {\n"
                            "  friend void Friend(S &) {}\n"
                            "}; }\n"
                            "void G() { F(); }\n",
                            "function Ours() in ours.h\n"
                            "  private\n"
                            "  callers unknown: other files can include it\n"
                            "function F() in source.cc\n"
                            "  private\n"
                            "  macro\n"
                            "  called by G()\n"
                            "function (anonymous namespace)::Friend((anonymous "
                            "namespace)::S &) in source.cc\n"
                            "  private\n"
                            "  friend\n"
                            "function G()\n",
                            "static void Ours() {}\n"}}),
    CaseName());

// A source and another in which the function, the last one, may say the same.
struct Bodies {
  std::string_view before;
  std::string_view after;
  bool are_same = false;
};

class BodyTest : public testing::TestWithParam<NamedInput<Bodies>> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(BodyTest, IsTheSameIfOnlyTheNameIsNot) {
  auto body = [](std::string_view text) -> absl::StatusOr<std::string> {
    ASSIGN_OR_RETURN(std::string written, Written({.text = text}));
    std::string hash;
    EXPECT_TRUE(RE2::PartialMatch(written, "(?s).*\n  body (\\w{16})\n", &hash))
        << written;
    return hash;
  };
  const Bodies &bodies = GetParam().input;
  ASSERT_OK_AND_ASSIGN(std::string before, body(bodies.before));
  ASSERT_OK_AND_ASSIGN(std::string after, body(bodies.after));
  EXPECT_EQ(before == after, bodies.are_same) << before << " " << after;
}

constexpr std::string_view kF = "int F(int a) { return a; }\n";
constexpr std::string_view kLambda = "auto l = [](int a) { return a; };\n";

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Functions, BodyTest,
    testing::Values(
        NamedInput<Bodies>{"CallsItself",
                           {"int F(int a) { return a ? F(a - 1) : 0; }\n",
                            "int\nGo(int a) {  // as before\n"
                            "  return a ? Go(a - 1) : 0;\n}\n",
                            true}},
        NamedInput<Bodies>{
            "MemberThatCallsItself",
            {"struct S { int M(int a) { return a ? M(a - 1) : 0; } };\n",
             "struct S { int N(int a) { return a ? N(a - 1) : 0; } };\n",
             true}},
        NamedInput<Bodies>{
            "TemplateThatCallsItself",
            {"template <int n> int F(int a) { return F<n>(a); }\n",
             "template <int n> int G(int a) { return G<n>(a); }\n", true}},
        NamedInput<Bodies>{"CallsItselfInAMacro",
                           {"#define ID(x) x\n"
                            "int F(int a) { return ID(F(a)); }\n",
                            "#define ID(x) x\n"
                            "int G(int a) { return ID(G(a)); }\n",
                            true}},
        NamedInput<Bodies>{"OfAClass",
                           {kF,
                            "struct S {\n"
                            "  static int M(int a) { return a; }\n};\n",
                            true}},
        NamedInput<Bodies>{"OneWordMore",
                           {kF, "int G(int a) { return -a; }\n"}},
        NamedInput<Bodies>{"AnotherParameter",
                           {kF, "int G(long a) { return a; }\n"}},
        NamedInput<Bodies>{"AnotherResult",
                           {kF, "long G(int a) { return a; }\n"}},
        NamedInput<Bodies>{"AnotherOneIsCalled",
                           {"void A(); void B();\nvoid F() { A(); }\n",
                            "void A(); void B();\nvoid F() { B(); }\n"}},
        NamedInput<Bodies>{"AnotherFirstValue",
                           {"struct S { S() : a(0) {} int a; };\n",
                            "struct S { S() : a(1) {} int a; };\n"}},
        NamedInput<Bodies>{"NoLongerConst",
                           {"struct S { void M() const {} };\n",
                            "struct S { void M() {} };\n"}},
        NamedInput<Bodies>{"AnotherTemplate",
                           {"template <int n = 1> int F() { return n; }\n",
                            "template <int n = 2> int F() { return n; }\n"}},
        // It is what the source says. What a macro stands for is not.
        NamedInput<Bodies>{"AMacroStandsForAnother",
                           {"#define N 1\nint F() { return N; }\n",
                            "#define N 2\nint F() { return N; }\n", true}},
        NamedInput<Bodies>{"MadeByAMacro",
                           {"#define F(name, n) int name() { return n; }\n"
                            "F(A, 1)\n",
                            "#define F(name, n) int name() { return n; }\n"
                            "F(A, 2)\n"}},
        NamedInput<Bodies>{
            "ALambda", {kLambda, "auto m = [](int a) { return a; };\n", true}},
        NamedInput<Bodies>{"AnotherLambda",
                           {kLambda, "auto l = [](int a) { return -a; };\n"}},
        NamedInput<Bodies>{
            "TheSecondLambdaIsAnother",
            {"int i = [] { return 1; }() + [] { return 1; }();\n",
             "int i = [] { return 1; }() + [] { return 2; }();\n"}}),
    CaseName());

}  // namespace
}  // namespace bedrock
