// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The whole check, clang-tidy's facts and the judgement of them, on small
// programs: a mistake of each kind, and the same mended.
//
// No proof, and none tried: clang says what a program is made of.
#include <string>
#include <string_view>
#include <utility>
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
using ::testing::UnorderedElementsAre;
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
    T &operator*() &;
    T &&operator*() &&;
    void reset();
  };
  template <typename... T>
  struct variant {};
  template <typename... T>
  struct tuple {
    template <typename U>
    void operator=(U &&);
  };
  template <typename... T>
  tuple<T &...> tie(T &...);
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

// The findings in the program of this file.
absl::StatusOr<std::vector<SharedFinding>> Findings(
    std::string_view text, std::vector<std::string> locks = {}) {
  ASSIGN_OR_RETURN(std::string of_file, FactsOf(absl::StrCat(kLibrary, text)));
  FactLines facts;
  RETURN_IF_ERROR(AddFacts("source.cc", of_file, facts));
  return Judge(facts, {.serving = "app::Serve",
                       .roots = {"app::Root"},
                       .locks = std::move(locks)});
}

// Their rows.
absl::StatusOr<std::vector<std::string>> Rows(std::string_view text,
                                              std::vector<std::string> locks) {
  ASSIGN_OR_RETURN(std::vector<SharedFinding> findings,
                   Findings(text, std::move(locks)));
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
  std::vector<std::string> locks = {};  // of the project
};

class SharedStateTest : public testing::TestWithParam<Case> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(SharedStateTest, Finds) {
  EXPECT_THAT(Rows(absl::StrCat(GetParam().text, kProgram), GetParam().locks),
              IsOkAndHolds(UnorderedElementsAreArray(GetParam().rows)));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    AWrite, SharedStateTest,
    testing::Values(
        Case{"ByItsName",
             "struct Root { int a; int b; };"
             "int Handler(Root &root) { root.a = 1; return root.b; }",
             {"Root::a|written"}},
        Case{"OfEachOperator",
             "struct Root { int a, b, c, d, e, f, g, h, i[2]; }; "
             "void Handler(Root &root) { root.a += 1; ++root.b; --root.c; "
             "(root.d) = 1; "
             "*&root.e = 1; (1, root.f) = 1; (root.h ? root.g : root.g) = 1; "
             "*root.i = 1; } ",
             {"Root::a|written", "Root::b|written", "Root::c|written",
              "Root::d|written", "Root::e|written", "Root::f|written",
              "Root::g|written", "Root::i|written"}},
        Case{
            "OfNoneThatOnlyReads",
            "enum { kOne }; "
            "struct Plain { int a; bool operator==(const Plain &) const = "
            "default; }; "
            "struct Custom { Custom(); Custom(const Custom &) {} }; "
            "struct Root { enum { kTwo }; int a; int b[2]; int c; Plain plain; "
            "Custom custom; static int Of(int a); }; "
            "bool Sum(const void *bytes, int count, ...); "
            "void Handler(Root &root) { "
            "int a = root.a; "
            "(void)root.a; if (root.b) {} if (&root.a == &root.c) {} "
            "const int *end = root.b + 1; const int &c = "
            "std::as_const(root.c); "
            "Plain plain = root.plain; if (plain == root.plain) {} "
            "Plain list[] = {root.plain, {root.a}}; Plain named{.a = root.a}; "
            "struct Held { Plain plain; } held{.plain = root.plain}; "
            "Custom custom = root.custom; Sum(&root.a, root.a, root.c); "
            "a = kOne + root.kTwo + root.Of(root.a) + "
            "(int)__builtin_expect(root.a, 1); "
            "} ",
            {}},
        Case{"ByAssembly",
             "struct Root { int a; int b; };"
             "void Handler(Root &root) { asm(\"\" : \"=r\"(root.a)); root.b; }",
             {"Root::a|written"}},
        Case{"ThroughAReference",
             "struct Root; struct Refers { int &a; }; "
             "struct Scope { int &a; explicit Scope(Root &root); }; "
             "struct Root { int a, b, c, d; }; "
             "Scope::Scope(Root &root) : a(root.c) {} "
             "int Handler(Root &root) { int &a = root.a; const int &b = "
             "root.b; a = 1; "
             "Refers refers{root.d}; refers.a = 1; return b; } ",
             {"Root::a|written", "Root::c|written", "Root::d|written"}},
        Case{"ByWhatIsReturned",
             "struct Root { int a, b, c; }; "
             "int &Get(Root &root) { return root.a; } "
             "const int &Read(Root &root) { return root.b; } "
             "int Value(Root &root) { return root.c; } void Handler(Root "
             "&root) {} ",
             {"Root::a|written"}},
        Case{"ThroughAPointer",
             "struct Root { int a, b, c, d, e; int *f; }; "
             "void Set(int *); int Get(const int *); void Log(const char *, "
             "...); "
             "void Handler(Root &root) { Set(&root.a); Get(&root.b); root.f = "
             "&root.c; "
             "Log(\"\", &root.d); *std::addressof(root.e) = 1; } ",
             {"Root::a|written", "Root::c|written", "Root::d|written",
              "Root::e|written", "Root::f|written", "Root::f|pointer"}},
        Case{"OfAnArray",
             "struct Root { int a[2]; int b[2]; };"
             "int Handler(Root &root) { root.a[1] = 1; return root.b[1]; }",
             {"Root::a|written"}},
        Case{"OfAStructOfC",
             "struct Root { stat a; stat b; stat c; };"
             "int Handler(Root &root) {"
             "  root.a.mode = 1; root.b = stat(); return root.c.mode; }",
             {"Root::a|written", "Root::b|written"}},
        Case{
            "OfAContainer",
            "struct Root { std::vector<int> a, b, c; std::map<int, int> d; "
            "std::optional<int> e; std::pair<int, int> f; std::vector<bool> g; "
            "std::array<int, 2> h; std::vector<int> i, j; }; "
            "void Handler(Root &root) { root.a.push_back(1); root.b[0] = 1; "
            "root.c.size(); root.d[1]; *root.e = 1; root.f.first = 1; "
            "root.g[0] = true; root.h[0] = 1; root.i.at(0) = 1; root.j = "
            "root.c; } ",
            {"Root::a|written", "Root::b|written", "Root::d|written",
             "Root::e|written", "Root::f|written", "Root::g|written",
             "Root::h|written", "Root::i|written", "Root::j|written"}},
        Case{
            "OfItsElements",
            "struct Part { int a; Part() {} }; "
            "struct Root { std::vector<int> a, b; std::vector<Part> parts; int "
            "c; }; "
            "void Handler(Root &root) { "
            "for (int &a : root.a) a = 1; for (const int &b : root.b) {} "
            "for (int b : root.b) {} for (Part &part : root.parts) part.a = 1; "
            "for (int &c = root.c; const int &b : root.b) c = 1; } ",
            {"Root::a|written", "Root::c|written", "Part::a|written"}},
        Case{"InAMethodOfAPart",
             "struct Part { int a; int b; void Set() { a = 1; }"
             "  int Get() const { return b; } Part() {} };"
             "struct Root { Part part; };"
             "int Handler(Root &root) { root.part.Set(); return "
             "root.part.Get(); }",
             {"Part::a|written"}},
        Case{"InABase",
             "struct Base { int a; Base() {} }; struct Root : Base {};"
             "void Handler(Root &root) { root.a = 1; }",
             {"Base::a|written"}},
        Case{"BehindAnInterface",
             "struct Face { virtual void Do() = 0; };"
             "struct Root { Face *const face = nullptr; };"
             "struct Real : Face { int a; void Do() override { a = 1; } };"
             "void Handler(Root &root) { root.face->Do(); }",
             {"Real::a|written"}},
        Case{"ByAnOperatorOfOurs",
             "struct Part { int a; Part() {} }; "
             "struct Add { void operator()(int &a) const { a = 1; } }; "
             "struct Put { void operator()(this Put, int &a) { a = 1; } }; "
             "void operator<<(Part &part, int &a) { a = 1; } "
             "struct Root { Part part; int a, b, c; }; "
             "void Handler(Root &root) { "
             "root.part << root.a; Add()(root.b); Put()(root.c); } ",
             {"Root::a|written", "Root::b|written", "Root::c|written"}},
        Case{"OfAnElementsPart",
             "struct Part { int a; Part() {} };"
             "struct Of { std::vector<Part> parts; std::optional<Part> one;"
             "  std::unique_ptr<Part> owned; std::variant<int, Part> either; };"
             "struct Root { Of of; };"
             "void Handler(Root &root) { root.of.one->a = 1; }",
             {"Part::a|written"}},
        Case{"OfAPartByAnyWay",
             "struct Part { int a, b, c, d, e, f, g, h, i, j; static inline "
             "int k; "
             "Part() {} Part &Get() { return *this; } }; "
             "struct Root { Part part; }; Part global; "
             "struct Scope { Root &root; }; struct Box { Part *part; }; "
             "Part &Find(Root &root) { return root.part; } Part &(*const "
             "kFind)(Root &) = "
             "Find; template <int N> Part &get(Box box) { return *box.part; } "
             "} namespace std { template <typename T> struct tuple_size; "
             "template <> struct tuple_size<app::Box> { static constexpr int "
             "value = 1; }; "
             "template <size_t N, typename T> struct tuple_element; "
             "template <> struct tuple_element<0, app::Box> { using type = "
             "app::Part &; }; "
             "} namespace app { "
             "void Handler(Root &root) { Find(root).a = 1; root.part.Get().b = "
             "1; "
             "std::vector<Part> list; list.emplace_back().c = 1; "
             "std::unique_ptr<Part> owned; owned->d = 1; global.e = 1; "
             "Part *part = &root.part; part->f = 1; Scope scope{root}; "
             "scope.root.part.g = 1; kFind(root).h = 1; Box box{part}; "
             "auto [of_box] = box; of_box.i = 1; std::move(root.part).j; "
             "root.part.k = 1; } ",
             {"Part::a|written", "Part::b|written", "Part::c|written",
              "Part::d|written", "Part::e|written", "Part::f|written",
              "Part::g|written", "Part::h|written", "Part::i|written",
              "Part::k|written"}},
        Case{
            "OfAWholeObject",
            "struct Deep { int b; Deep() {} }; "
            "struct Part { int a; Deep deep; Part() {} }; struct Two { int c; "
            "Two() {} }; "
            "struct Root { Part part; Two two; }; "
            "void Handler(Root &root) { Part &part = root.part; part = Part(); "
            "Two two; root.two = two; } ",
            {"Deep::b|written", "Part::a|written", "Two::c|written"}},
        Case{
            "OfAWholeObjectByTheLibrary",
            "struct Part { int a; Part() {} }; struct Two { int b; Two() {} }; "
            "struct Root { Part part; Two two; }; "
            "void Handler(Root &root) { Part other; std::swap(root.part, "
            "other); "
            "Two two; std::ranges::exchange(root.two, two); } ",
            {"Part::a|written", "Two::b|written"}},
        Case{"OfNoneThatTheLibraryPassesOn",
             "struct Part { int a; Part() {} }; struct Root { Part part; }; "
             "void Handler(Root &root) { std::function<void(Part &)> call; "
             "call(root.part); std::ref(root.part); "
             "std::reference_wrapper<Part> refers(root.part); std::vector<Part "
             "*> list; "
             "list.emplace_back(&root.part); std::vector<Part *> other; "
             "list.swap(other); std::append(std::vector<int>()); "
             "Part &same = std::forward<Part &>(root.part); std::vector<Part> "
             "copies; copies.emplace_back(root.part); } ",
             {}},
        Case{"ByAMoveOfAnyForm",
             "struct A { int a; }; struct B { int b; }; struct C { int c; }; "
             "struct D { int d; }; struct E { int e; }; struct F { int f; }; "
             "struct G { int g; }; "
             "struct Root { A a; B b; std::optional<C> c; D d; E e; F f; G g; "
             "}; void Take(E &&e) { E mine = std::forward<E>(e); } "
             "void Handler(Root &root) { A a = std::move(root.a); "
             "B b = static_cast<B &&>(root.b); C c = *std::move(root.c); "
             "D d; d = static_cast<D &&>(root.d); Take(std::move(root.e)); "
             "std::vector<F> fs; fs.emplace_back(static_cast<F &&>(root.f)); "
             "auto taken = [g = static_cast<G &&>(root.g)] {}; } ",
             {"A::a|written", "B::b|written", "C::c|written", "D::d|written",
              "E::e|written", "F::f|written", "G::g|written"}},
        Case{"OfWhatTheLibraryHolds",
             "struct A { int a; }; struct B { int b; }; struct C { int c; }; "
             "struct D { int d; }; struct Root { std::vector<A> a; "
             "std::pair<int, B> b; std::vector<C> c; }; std::vector<D> global; "
             "void Order(std::vector<A> &list) { "
             "std::swap(*list.begin(), *list.end()); } "
             "void Handler(Root &root) { Order(root.a); "
             "root.b = std::pair<int, B>(); root.c.size(); "
             "global.emplace_back(D()); } ",
             {"A::a|written", "B::b|written", "D::d|written", "Root::a|written",
              "Root::b|written", "global|written"}},
        Case{"ByATie",
             "struct A { int a; }; struct Root { A a; int b; }; "
             "void Handler(Root &root) { std::tie(root.a, root.b) = 1; } ",
             {"A::a|written", "Root::b|written"}},
        Case{
            "ByAFunctionThatIsNotSeen",
            "struct Part { int a; Part() {} }; struct Two { int b; Two() {} }; "
            "struct Three { int c; Three() {} void Set(); void Get() const; }; "
            "struct Root { Part part; Two two; Three three; }; "
            "void Fill(Part &part); void Read(const Part &part); void Take(Two "
            "&&two); "
            "void Log(const char *, ...); "
            "void Handler(Root &root) { Fill(root.part); Read(root.part); "
            "Take(Two()); "
            "root.three.Set(); root.three.Get(); } ",
            {"Part::a|written", "Three::c|written"}},
        Case{
            "ByAFunctionThatOnlyAPointerNames",
            "struct Part { int a; Part() {} }; struct Two { int b; Two() {} }; "
            "struct Root { Part part; Two two; int c; }; "
            "void Fill(int count, int &c, Part &part, const Two &two); "
            "void (*const kFill)(int, int &, Part &, const Two &) = Fill; "
            "void Handler(Root &root) { kFill(1, root.c, root.part, root.two); "
            "} ",
            {"Part::a|written", "Root::c|written"}},
        Case{"ThroughAPointerToAMember",
             "struct Part { int a, b; Part() {} void Set() { b = 1; } }; "
             "struct Root { Part part; }; "
             "void Handler(Root &root) { root.part.*(&Part::a) = 1; "
             "(root.part.*(&Part::Set))(); } ",
             {"Part::a|written", "Part::b|written"}},
        Case{
            "OfItsBytes",
            "struct Part { int a; Part() {} }; struct Two { int b; Two() {} }; "
            "struct Root { Part part; Two two; int c, d, e; }; "
            "void Fill(void *bytes); void Handler(Root &root) { "
            "Fill(&root.part); "
            "reinterpret_cast<char &>(root.two) = 1; Fill(&root.c); "
            "reinterpret_cast<char &>(root.d) = 1; "
            "auto address = reinterpret_cast<unsigned long>(&root.e); } ",
            {"Part::a|written", "Two::b|written", "Root::c|written",
             "Root::d|written", "Root::e|written"}},
        Case{"OfAMutableInAConst",
             "struct Part { int a; mutable int b; Part() {} };"
             "struct Root { const Part part; };"
             "void Handler(Root &root) { root.part.b = 1; }",
             {"Part::b|written"}},
        Case{"InAStructuredBinding",
             "struct Part { int a; int b; Part() {} }; "
             "struct Root { Part part; int c[2]; const stat d = {}; }; "
             "void Handler(Root &root) { auto &[a, b] = root.part; a = b; "
             "auto [c, d] = root.part; d = c; auto [e, f] = root.c; e = f; "
             "auto &[g] = root.d; e = g; } ",
             {"Part::a|written"}},
        Case{"InAGenericLambda",
             "struct Part { int a; Part() {} }; struct Root { Part part; };"
             "void Handler(Root &root) {"
             "  auto set = [](auto &part) { part.a = 1; }; set(root.part); }",
             {"Part::a|written"}},
        Case{"InATemplate",
             "struct Part { int a; Part() {} }; struct Root { Part part; };"
             "template <typename T> void Set(T &part) { part.a = 1; }"
             "void Handler(Root &root) { Set(root.part); }",
             {"Part::a|written"}},
        Case{"OfALocalIsNone",
             "struct Base { int a; Base() {} }; struct Part : Base { int b; "
             "Part() {} }; "
             "struct Root { Part part; }; "
             "void Handler(Root &root) { Part part; part.a = 1; (part).b = 1; "
             "Part parts[2]; parts[0].a = 1; (*parts).b = 1; "
             "static_cast<Part &>(static_cast<Base &>(part)).b = 1; "
             "std::vector<Part> list; list.size(); list[0].a = 1; list.at(0).b "
             "= 1; "
             "std::move(part).b; part = Part(); Part() = Part(); } ",
             {}},
        Case{"OfALocalThatIsKept",
             "struct Part { int a, b, c, d; Part() {} }; void Read(const Part "
             "&part); "
             "struct Own { int e; Own(); Own(const Own &own); }; "
             "struct Root { Part *part = nullptr; Own own; void Keep(Part &p); "
             "Root() {} }; "
             "void Handler(Root &root) { Part part; root.Keep(part); part.a = "
             "1; "
             "Part parts[2]; root.part = parts; parts[1].b = 1; "
             "Part used; [&] { used.c = 1; }; Part read; Read(read); read.d = "
             "1; "
             "Part more[2]; Part (&all)[2] = more; Own own; Own copy = own; "
             "own.e = 1; } ",
             {"Part::a|written", "Part::b|written", "Part::c|written",
              "Part::d|written", "Own::e|written", "Root::part|written"}}),
    CaseName());

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    WhenItRuns, SharedStateTest,
    testing::Values(
        Case{"AConstructorMakesItsOwnObject",
             "struct Part { int a; explicit Part(int b) { a = b; } };"
             "struct Root { Part part = Part(1); };"
             "void Handler(Root &root) { Part part(2); }",
             {}},
        Case{"AConstructorWritesAnother",
             "struct Part { int a; Part() {} };"
             "struct Scope { explicit Scope(Part &part) { part.a = 1; } };"
             "struct Root { Part part; };"
             "void Handler(Root &root) { Scope scope(root.part); }",
             {"Part::a|written"}},
        Case{"ALambdaOfAConstructor",
             "struct Root { int a; Root() { auto set = [this] { a = 1; }; } };"
             "void Handler(Root &root) {}",
             {"Root::a|written"}},
        Case{
            "OfEachFunctionThatRunsWhileItServes",
            "struct Root { Root(); }; void Later(void (*)()); "
            "\n#define WRITES(name) int of_##name; void name() { of_##name = "
            "1; }\n"
            "WRITES(ByACall) WRITES(ByItsName) WRITES(ByNoneThatIsSeen) "
            "WRITES(ByAMethod) "
            "WRITES(ByALambda) WRITES(ByAGenericLambda) WRITES(ByADestructor) "
            "WRITES(ByAnInterface) WRITES(ByACoroutine) WRITES(ByADefault) "
            "WRITES(ByAnHeir) WRITES(ByTheLibrary) WRITES(OnlyBefore) "
            "WRITES(InASizeof) "
            "struct Has { void Do() { ByAMethod(); } }; "
            "struct Ends { ~Ends() { ByADestructor(); } }; "
            "struct Face { virtual void Do() { ByAnInterface(); } }; "
            "struct Held { int a = (ByADefault(), 1); }; "
            "struct Part { explicit Part(int) { ByAnHeir(); } }; "
            "struct Heir : Part { using Part::Part; }; "
            "struct Moved { Moved(); Moved(Moved &&) { ByTheLibrary(); } "
            "void operator=(Moved &&); }; "
            "struct Task { struct promise_type { Task get_return_object(); "
            "struct Go { "
            "bool await_ready() noexcept; void await_suspend(void *) noexcept; "
            "void await_resume() noexcept; }; Go initial_suspend(); void "
            "return_void(); "
            "Go final_suspend() noexcept; void unhandled_exception(); }; }; "
            "} namespace std { template <typename R, typename... A> "
            "struct coroutine_traits { using promise_type = typename "
            "R::promise_type; }; "
            "template <typename P = void> struct coroutine_handle { "
            "static coroutine_handle from_address(void *) noexcept; "
            "operator void *() noexcept; }; "
            "} namespace app { Task Resumed() { ByACoroutine(); co_return; } "
            "int first; int First() { return first = 1; } const int kFirst = "
            "First(); "
            "Root::Root() { ByACall(); ByAMethod(); ByALambda(); "
            "ByAGenericLambda(); "
            "ByADestructor(); ByAnInterface(); ByACoroutine(); ByADefault(); "
            "ByAnHeir(); "
            "ByTheLibrary(); OnlyBefore(); InASizeof(); Later(ByItsName); "
            "Resumed(); "
            "Has().Do(); Part part(1); [] { ByALambda(); }; "
            "[](auto) { ByAGenericLambda(); }(__builtin_abs(1)); "
            "Moved a, b; std::swap(a, b); std::addressof(a); } "
            "void Handler(Root &root) { ByACall(); Has().Do(); Heir heir(1); "
            "(void)sizeof((InASizeof(), 1)); (void)noexcept(InASizeof()); "
            "(void)requires { InASizeof(); }; decltype((InASizeof(), 1)) a; } ",
            {"of_ByACall|written", "of_ByItsName|written",
             "of_ByNoneThatIsSeen|written", "of_ByAMethod|written",
             "of_ByALambda|written", "of_ByAGenericLambda|written",
             "of_ByADestructor|written", "of_ByAnInterface|written",
             "of_ByACoroutine|written", "of_ByADefault|written",
             "of_ByAnHeir|written", "of_ByTheLibrary|written"}}),
    CaseName());

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    AGuard, SharedStateTest,
    testing::Values(
        Case{"OfALock",
             "struct Root { absl::Mutex mutex; absl::Mutex *const other = "
             "nullptr; "
             "std::vector<int> a __attribute__((guarded_by(mutex))); "
             "int *b __attribute__((guarded_by(mutex), pt_guarded_by(mutex))); "
             "int *const c __attribute__((pt_guarded_by(mutex))) = nullptr; "
             "int d __attribute__((guarded_by(other))); "
             "Root(); }; "
             "absl::Mutex lock; int global __attribute__((guarded_by(lock))); "
             "void Handler(Root &root) { root.mutex.Lock(); "
             "root.a.push_back(1); "
             "*root.b = 1; *root.c = 1; root.mutex.Unlock(); "
             "root.other->Lock(); "
             "root.d = 1; root.other->Unlock(); lock.Lock(); global = 1; "
             "lock.Unlock(); } ",
             {"Root::a|guarded", "Root::b|guarded", "Root::c|guarded",
              "Root::d|guarded", "global|guarded"}},
        Case{
            "OfNoLock",
            "struct __attribute__((capability(\"role\"))) Role {}; "
            "struct Root { Role role; int a __attribute__((guarded_by(role))); "
            "absl::Mutex mutex; "
            "int c __attribute__((guarded_by(mutex, role))); "
            "int d; int e __attribute__((guarded_by(d))); "
            "absl::Mutex *const lock = nullptr; int b "
            "__attribute__((guarded_by(lock))); "
            "Root(); }; void Handler(Root &root) {} ",
            {"Root::a|guard", "Root::c|guard", "Root::e|guard"}},
        Case{"OfALockOfTheProject",
             "struct __attribute__((capability(\"mutex\"))) Lock { int owner; "
             "void Take() __attribute__((acquire_capability())) { owner = 1; } "
             "void Give() __attribute__((release_capability())) { owner = 0; } "
             "}; struct Root { Lock lock; Lock *const other = nullptr; "
             "int a __attribute__((guarded_by(lock))); "
             "int *const b __attribute__((pt_guarded_by(other))) = nullptr; "
             "Root(); }; void Handler(Root &root) { root.lock.Take(); "
             "root.a = 1; root.lock.Give(); } ",
             {"Root::a|guarded", "Root::b|guarded"},
             {"app::Lock"}},
        Case{"OfThePointerAlone",
             "struct Root { absl::Mutex mutex; Root() {}"
             "  int *a __attribute__((guarded_by(mutex))); };"
             "void Handler(Root &root) {}",
             {"Root::a|pointer"}},
        Case{"ThatClangDoesNotLookAt",
             "struct Root { absl::Mutex mutex; Root() {} "
             "int a __attribute__((guarded_by(mutex))); "
             "int b __attribute__((guarded_by(mutex))); int c = b; }; "
             "absl::Mutex lock; int global __attribute__((guarded_by(lock))); "
             "void Handler(Root &root) "
             "__attribute__((no_thread_safety_analysis)) "
             "{ root.a = 1; global = 1; } ",
             {"Root::a|guarded", "Root::a|unchecked", "Root::b|unchecked",
              "global|guarded", "global|unchecked"}},
        Case{"ThatAConstructorPassesOver",
             "struct Root { absl::Mutex mutex; Root() { a = 0; }"
             "  int a __attribute__((guarded_by(mutex))); };"
             "struct Scope { explicit Scope(Root &root) { root.a = 1; } };"
             "void Handler(Root &root) { Scope scope(root); }",
             {"Root::a|guarded", "Root::a|unchecked"}},
        Case{"WhoseWarningIsOff",
             "struct Root { absl::Mutex mutex; Root() {}"
             "  int a __attribute__((guarded_by(mutex))); };\n"
             "#pragma clang diagnostic ignored \"-Wthread-safety\"\n"
             "void Handler(Root &root) { root.a = 1; }",
             {"Root::a|guarded", "Root::a|unchecked"}},
        Case{"OfAnAtomic",
             "struct Root { std::atomic<int> a; absl::Mutex mutex; "
             "_Atomic(int) b; }; "
             "void Handler(Root &root) { root.a.store(1); root.b = 1; } ",
             {"Root::a|atomic", "Root::b|atomic"}}),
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
             {"Root::(base)|opaque"}},
        Case{"AConstThatIsTakenAway",
             "struct Root {}; void Set(const int &a) { const_cast<int &>(a) = "
             "1; } "
             "void Handler(Root &root) { Set(1); const int a = 1; "
             "const_cast<int &>(a); "
             "const_cast<int &>(static_cast<const int &>(1)); } ",
             {"Set|cast"}}),
    CaseName());

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    AVariable, SharedStateTest,
    testing::Values(
        Case{"OfTheProgram",
             "struct Root {}; int a; int b; const int c = 1;"
             "int Handler(Root &root) { a = 1; return b + c; }",
             {"a|written"}},
        Case{"OfAFunction",
             "struct Root {};"
             "int Next() { static int a; static std::atomic<int> "
             "b; return ++a; }"
             "void Handler(Root &root) { Next(); }",
             {"Next()::a|written"}},
        Case{"OfAThread",
             "struct Root {}; thread_local int a;"
             "void Handler(Root &root) {}",
             {"a|thread_local"}},
        Case{"OfAnotherProject",
             "struct Root {}; extern int theirs; "
             "void Handler(Root &root) { theirs = 1; std::shared = 1; } ",
             {"theirs|written"}},
        Case{"OfTheCLibrary",
             "struct Root {}; void Print(_IO_FILE *file); "
             "void Handler(Root &root) { Print(stdout); } ",
             {"stdout|pointer"}},
        Case{"ThatIsAReference",
             "struct Root {}; int a; int &b = a; void Handler(Root &root) { b "
             "= 1; } ",
             {"b|pointer"}},
        Case{"OfAClassInNoNamespace",
             "} struct Theirs { int a; void Set() { a = 1; } }; "
             "int Next(Theirs &theirs) { theirs.Set(); return theirs.a; } int "
             "a; int &b = a; "
             "namespace app { "
             "struct Root { Theirs theirs; }; void Handler(Root &root) {} ",
             {"Theirs::a|written", "b|pointer"}}),
    CaseName());

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    OfAWholeObject, SharedStateTest,
    testing::Values(
        Case{"ByAssembly",
             "struct A { int a; }; struct B { int b; }; struct C { int c; }; "
             "struct Root { A a; B *b; C c; }; "
             "void Handler(Root &root) { asm(\"\" : : \"r\"(&root.a)); "
             "asm(\"\" : : \"r\"(root.b)); asm(\"\" : \"+m\"(root.c)); } ",
             {"A::a|written", "B::b|written", "C::c|written"}},
        Case{"ByItsAddressAsANumber",
             "struct A { int a; }; struct B { int b; }; "
             "struct Root { A a; B *b; }; "
             "void Handler(Root &root) { (void)(unsigned long)&root.a; "
             "(void)(unsigned long)root.b; } ",
             {"A::a|written", "B::b|written"}},
        Case{"OfABaseAndInAnArray",
             "struct A { int a; }; struct B : A { int b; }; "
             "struct C { int c; }; struct D { int d; }; struct E { int e; }; "
             "struct F { int f; }; void Later(F (*f)[2]); "
             "struct Root { B b; C c[2]; D (*d)[2]; E (*e)[2]; F (*f)[2]; }; "
             "void Handler(Root &root) { asm(\"\" : \"+m\"(root.b)); "
             "asm(\"\" : \"+m\"(root.c)); asm(\"\" : : \"r\"(root.d)); "
             "__builtin_memset(root.e, 0, 8); Later(root.f); } ",
             {"A::a|written", "B::b|written", "Root::c|written", "C::c|written",
              "D::d|written", "E::e|written", "F::f|written", "Root::d|pointer",
              "Root::e|pointer", "Root::f|pointer"}},
        Case{"ByAnOperationThatIsNotKnown",
             "struct A { int a; }; struct Root { A a; } global; "
             "void Handler(Root &root) { A a; "
             "__atomic_store(&root.a, &a, 0); "
             "__atomic_store(&global.a, &a, 0); } ",
             {"A::a|written"}},
        Case{"ByAnAtomicOperationElsewhere",
             "struct A { int a; }; struct Root { A a; }; "
             "void Store(A &to) { A a; __atomic_store(&to, &a, 0); } "
             "void Handler(Root &root) { Store(root.a); } ",
             {"A::a|written"}}),
    CaseName());

// The program is linked as IR, which has places and no names.
TEST(SharedStateFileTest, AFindingSaysWhereItLies) {
  ASSERT_OK_AND_ASSIGN(
      std::vector<SharedFinding> findings,
      Findings(absl::StrCat(
          "struct Part { char a; int *b; int c : 3; int d : 7; };"
          "struct Root { char a; Part part; int &b; Root(); }; struct Later;"
          "extern Later later; void *Take(Later &later);"
          "void Count(int) { static int n; ++n; }"
          "void Count(char) { static char n; ++n; }"
          "void Handler(Root &root) { Count(1); Count('a'); Take(later);"
          "root.part.a = root.part.d = 1; root.part.b = nullptr; }",
          kProgram)));
  std::vector<std::string> places;
  for (const SharedFinding &finding : findings) {
    for (const Layout &layout : finding.layouts) {
      places.push_back(absl::StrCat(finding.kind, " ", layout.record, " ",
                                    layout.offset, " ", layout.size, " ",
                                    layout.record_size));
    }
  }
  EXPECT_THAT(
      places,
      UnorderedElementsAre(
          "written app::Part 0 8 192", "written app::Part 64 64 192",
          "pointer app::Part 64 64 192", "written app::Part 131 7 192",
          "pointer app::Root 256 64 320", "written _ZZN3app5CountEiE1n 0 32 32",
          "written _ZZN3app5CountEcE1n 0 8 8"));
}

TEST(SharedStateFileTest, FactsThatCannotBeWrittenAreAnError) {
  ASSERT_OK_AND_ASSIGN(ProgramRun run, WriteFacts("", "/none/facts"));
  EXPECT_NE(run.wait_status, 0);
  EXPECT_THAT(run.output, HasSubstr("cannot write /none/facts"));
}

}  // namespace
}  // namespace bedrock
