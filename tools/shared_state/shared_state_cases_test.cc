// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The whole check, clang-tidy's facts and the judgement of them, on small
// programs: a mistake of each kind, and the same mended.
//
// No proof, and none tried: clang says what a program is made of.
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status_macros.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/ret_check.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/case_name.h"
#include "bedrock/testonly/test_argument.h"
#include "bedrock/whole_file.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "re2/re2.h"
#include "tools/shared_state/facts.h"
#include "tools/shared_state/judge.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOkAndHolds;
using ::testing::HasSubstr;
using ::testing::UnorderedElementsAreArray;

// The library's types, which are known by their names, and a lock.
constexpr std::string_view kLibrary = R"cc(
  using size_t = decltype(sizeof(0));
  void *operator new(size_t, void *place) noexcept;
  namespace std {
  inline namespace __1 {
  template <typename T>
  struct remove_reference {
    using type = T;
  };
  template <typename T>
  struct remove_reference<T &> {
    using type = T;
  };
  template <typename T>
  constexpr typename remove_reference<T>::type &&move(T &&t) noexcept {
    return static_cast<typename remove_reference<T>::type &&>(t);
  }
  template <typename T>
  constexpr T &&forward(typename remove_reference<T>::type &t) noexcept {
    return static_cast<T &&>(t);
  }
  template <typename T>
  constexpr const T &as_const(T &t) noexcept {
    return t;
  }
  template <typename T>
  T *addressof(T &t) noexcept {
    return reinterpret_cast<T *>(
        &const_cast<char &>(reinterpret_cast<const volatile char &>(t)));
  }
  template <typename T>
  void swap(T &a, T &b) {
    T c = move(a);
    a = move(b);
    b = move(c);
  }
  namespace ranges {
  struct exchanger {
    template <typename A, typename B>
    void operator()(A &&, B &&) const;
  };
  inline constexpr exchanger exchange;
  }  // namespace ranges
  inline int shared;
  template <typename T>
  struct less;
  template <typename A, typename B>
  struct pair {
    A first;
    B second;
  };
  template <typename T, size_t N>
  struct array {
    T &operator[](size_t);
  };
  template <typename T>
  struct span {};
  template <typename T>
  struct reference_wrapper {
    reference_wrapper(T &);
  };
  template <typename T>
  reference_wrapper<T> ref(T &);
  template <typename T>
  struct vector {
    T *begin();
    T *end();
    const T *begin() const;
    const T *end() const;
    size_t size() const;
    void push_back(const T &);
    template <typename... A>
    T &emplace_back(A &&...);
    T &at(size_t);
    void swap(vector &);
    T &operator[](size_t);
    const T &operator[](size_t) const;
  };
  template <>
  struct vector<bool> {
    struct reference {
      void operator=(bool);
    };
    reference operator[](size_t);
  };
  template <typename T>
  void append(vector<T> &&);
  template <typename K, typename V, typename C = less<K>>
  struct map {
    V &operator[](const K &);
    V &at(const K &);
  };
  template <typename T>
  struct optional {
    T *operator->();
    T &operator*();
    void reset();
  };
  template <typename... T>
  struct variant {};
  template <typename T>
  struct unique_ptr {
    T *operator->() const;
    T &operator*() const;
  };
  template <typename T>
  struct atomic {
    void store(T);
  };
  template <typename T>
  struct function;
  template <typename... A>
  struct function<void(A...)> {
    void operator()(A...) const;
  };
  struct ostream {};
  }  // namespace __1
  }  // namespace std
  namespace absl {
  struct __attribute__((capability("mutex"))) Mutex {
    void Lock() __attribute__((acquire_capability()));
    void Unlock() __attribute__((release_capability()));
  };
  }  // namespace absl
  struct stat {
    int mode;
  };
  struct _IO_FILE {
    void *buffer;
  };
  extern _IO_FILE *stdout;
  namespace app {
)cc";

// What calls the case's Handler for each request.
constexpr std::string_view kProgram = R"cc(
  void Serve(Root &root) {
    Handler(root);
  }
  }  // namespace app
  int main() {
    app::Root root;
    app::Serve(root);
  }
)cc";

// Runs clang-tidy on `text`, for its facts in the file `output`.
absl::StatusOr<ProgramRun> WriteFacts(std::string_view text,
                                      std::string_view output) {
  std::string path = absl::StrCat(testing::TempDir(), "/source.cc");
  RETURN_IF_ERROR(WriteStringToFile(path, text));
  std::string program = TestArgument("clang_tidy");
  std::vector<std::string> argv = {
      program,
      "--quiet",
      absl::StrCat("--config={CheckOptions: {bedrock-shared-state.Output: '",
                   output, "'}}"),
      "--checks=-*,bedrock-shared-state",
      absl::StrCat("--load=", TestArgument("plugin")),
      path,
      "--",
      "-xc++",
      "-std=c++23",
      "-nostdinc",
      "-Wno-everything",
      "-Wthread-safety"};
  return RunProgram(program, argv, Capture::kOutput);
}

absl::StatusOr<std::string> FactsOf(std::string_view text) {
  std::string output = absl::StrCat(testing::TempDir(), "/facts");
  ASSIGN_OR_RETURN(ProgramRun run, WriteFacts(text, output));
  RET_CHECK(run.wait_status == 0) << run.output;
  return ReadFileToString(output);
}

// The rows of the findings in the program of this file.
absl::StatusOr<std::vector<std::string>> Rows(std::string_view text) {
  ASSIGN_OR_RETURN(std::string of_file, FactsOf(absl::StrCat(kLibrary, text)));
  FactLines facts;
  RETURN_IF_ERROR(AddFacts("source.cc", of_file, facts));
  ASSIGN_OR_RETURN(
      std::vector<SharedFinding> findings,
      Judge(facts, {.serving = "app::Serve", .roots = {"app::Root"}}));
  std::vector<std::string> rows;
  rows.reserve(findings.size());
  for (const SharedFinding &finding : findings) {
    std::string row = absl::StrCat(finding.name, "|", finding.kind);
    // Without the file of what is its file's own.
    RE2::GlobalReplace(&row, "^app::|@[^|]*", "");
    rows.push_back(row);
  }
  return rows;
}

// A program whose Root and Handler are in `text`, and its findings.
struct Case {
  std::string_view name;
  std::string_view text;
  std::vector<std::string_view> rows;
};

class SharedStateTest : public testing::TestWithParam<Case> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(SharedStateTest, Finds) {
  EXPECT_THAT(Rows(absl::StrCat(GetParam().text, kProgram)),
              IsOkAndHolds(UnorderedElementsAreArray(GetParam().rows)));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    AGuard, SharedStateTest,
    testing::Values(
        Case{
            "OfNoLock",
            "struct __attribute__((capability(\"role\"))) Role {}; "
            "struct Root { Role role; int a __attribute__((guarded_by(role))); "
            "absl::Mutex *const lock = nullptr; int b "
            "__attribute__((guarded_by(lock))); "
            "Root(); }; void Handler(Root &root) {} ",
            {"Root::a|guard"}},
        Case{"OfThePointerAlone",
             "struct Root { absl::Mutex mutex; Root() {}"
             "  int *a __attribute__((guarded_by(mutex))); };"
             "void Handler(Root &root) {}",
             {"Root::a|pointer"}}),
    CaseName());

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    WhatIsNotFollowed, SharedStateTest,
    testing::Values(
        Case{"APointerToWhatHasNoFields",
             "} struct Theirs { Theirs(); int *const o = nullptr; }; namespace "
             "app { "
             "struct Base { Base(); int *const p = nullptr; }; void Stop(); "
             "enum { kTwo }; void Take(void (*)()); "
             "struct Root : Base { Root(); enum { kOne }; Theirs theirs; int "
             "&a; "
             "const std::vector<int> *const b = nullptr; std::unique_ptr<int> "
             "c; "
             "std::atomic<int> *const d = nullptr; const std::span<int> e; "
             "mutable int *f; _Atomic(int *) g; int *const h[2] = {}; "
             "const std::variant<int, int *> i; const std::array<int *, 2> j; "
             "const std::map<int, int *> k; std::atomic<int *> l; "
             "const std::vector<Theirs> theirs_too; void (*const stop)() = "
             "Stop; "
             "absl::Mutex *const lock = nullptr; "
             "static inline int *const m = nullptr; }; "
             "void Handler(Root &root) { auto handle = [&root] { root.m; "
             "root.kOne; }; "
             "static int *const n = nullptr; Take(Stop); std::addressof(root); "
             "__builtin_abs(kTwo); try {} catch (...) {} } ",
             {"Base::p|pointer", "Handler()::n|pointer", "Theirs::o|pointer",
              "Root::a|pointer", "Root::b|pointer", "Root::c|pointer",
              "Root::d|pointer", "Root::e|pointer", "Root::f|pointer",
              "Root::g|pointer", "Root::h|pointer", "Root::i|pointer",
              "Root::j|pointer", "Root::k|pointer", "Root::l|pointer",
              "Root::m|pointer"}},
        Case{"ALiteralsPointerIsKnown",
             "constexpr const char *kA = \"a\"; const char *const kB = kA;"
             "struct Root {}; void Handler(Root &root) {}",
             {"kB|pointer"}},
        Case{"APointerToVoid",
             "struct Root { void *const a = nullptr; }; void Handler(Root "
             "&root) {}",
             {"Root::a|void"}},
        Case{"WhatCanBeCalled",
             "struct Root { const std::function<void()> a; };"
             "void Handler(Root &root) {}",
             {"Root::a|callable"}},
        Case{"AStructOfCsThatPointsToItsKind",
             "}  struct node { node *next; int a; };  namespace app {"
             "struct Root { const node a = {}; }; void Handler(Root &root) {}",
             {"Root::a|pointer"}},
        Case{"ATypeThatNoFileDefines",
             "struct Hidden; } struct Unseen; namespace app { "
             "struct Root { Hidden *const a = nullptr; Unseen *const b = "
             "nullptr; }; "
             "void Handler(Root &root) {} ",
             {"Root::a|opaque", "Root::b|opaque"}},
        Case{"ATypeThatIsNotKnown",
             "typedef int Four __attribute__((vector_size(16))); "
             "struct Root { std::ostream *const a = nullptr; const "
             "std::ostream b; "
             "const Four c; Root(); }; void Handler(Root &root) {} ",
             {"Root::a|opaque", "Root::a|pointer", "Root::b|opaque",
              "Root::c|opaque"}},
        Case{"AUnion",
             "union Either { int a; float b; Either() {} };"
             "struct Root { Either either; }; void Handler(Root &root) {}",
             {"Root::either|union"}},
        Case{"ABaseOfTheLibrary",
             "struct Root : std::pair<int, int>, std::span<int> {}; "
             "void Handler(Root &root) { root.first = 1; } ",
             {"Root::(base)|opaque"}}),
    CaseName());

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    AVariable, SharedStateTest,
    testing::Values(
        Case{"OfAThread",
             "struct Root {}; thread_local int a;"
             "void Handler(Root &root) {}",
             {"a|thread_local"}},
        Case{"OfTheCLibrary",
             "struct Root {}; void Print(_IO_FILE *file); "
             "void Handler(Root &root) { Print(stdout); } ",
             {"stdout|pointer"}},
        Case{"ThatIsAReference",
             "struct Root {}; int a; int &b = a; void Handler(Root &root) { b "
             "= 1; } ",
             {"b|pointer"}}),
    CaseName());

TEST(SharedStateFileTest, FactsThatCannotBeWrittenAreAnError) {
  ASSERT_OK_AND_ASSIGN(ProgramRun run, WriteFacts("", "/none/facts"));
  EXPECT_NE(run.wait_status, 0);
  EXPECT_THAT(run.output, HasSubstr("cannot write /none/facts"));
}

}  // namespace
}  // namespace bedrock
