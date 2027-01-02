// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What bedrock-ends-at-pause refuses, each line marked, and what it accepts.
//
// No proof, and none tried: clang says what a program is made of.
#include <string_view>

#include "absl/status/status_matchers.h"
#include "bedrock/testonly/case_name.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "tools/tidy_plugin/testonly/plugin_findings.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOkAndHolds;
using ::testing::IsEmpty;

// Stand-ins: coroutines as the language knows them, ringwork's types as
// co.h has them, and a token.
constexpr std::string_view kLibrary = R"(
  namespace std {
  template <typename R, typename...>
  struct coroutine_traits {
    using promise_type = typename R::promise_type;
  };
  template <typename P = void>
  struct coroutine_handle {
    static coroutine_handle from_address(void *) noexcept;
    operator coroutine_handle<>() const noexcept;
  };
  template <>
  struct coroutine_handle<void> {
    static coroutine_handle from_address(void *) noexcept;
  };
  struct suspend_always {
    bool await_ready() noexcept;
    void await_suspend(coroutine_handle<>) noexcept;
    void await_resume() noexcept;
  };
  template <typename T>
  T &&move(T &t) noexcept;
  template <typename T>
  struct optional {
    optional();
    optional(T &&);
    T &operator*();
    T *begin();
    T *end();
  };
  template <typename T>
  struct unique_ptr {
    T *pointer;
  };
  template <typename... T>
  struct tuple {};
  }  // namespace std
  namespace co {
  template <typename T>
  struct Promise;
  template <typename T>
  struct Unawaited {
    std::coroutine_handle<Promise<T>> handle;
  };
  template <typename T>
  struct Co : Unawaited<T> {
    using promise_type = Promise<T>;
  };
  template <typename T>
  struct ShieldedCo : Unawaited<T> {};
  template <typename T>
  struct CancellableCo : Unawaited<T> {};
  template <typename... T>
  struct CoGroup {
    std::tuple<Unawaited<T>...> tasks;
  };
  template <typename T>
  struct Awaiter {
    Co<T> task;
    bool await_ready();
    void await_suspend(std::coroutine_handle<>);
    T await_resume();
  };
  template <typename T>
  struct Promise {
    std::optional<T> value;
    Co<T> get_return_object();
    std::suspend_always initial_suspend() noexcept;
    std::suspend_always final_suspend() noexcept;
    void return_value(T);
    void unhandled_exception();
    std::suspend_always yield_value(T);
    template <typename U>
    Awaiter<U> await_transform(Co<U>);
    template <typename U>
    Awaiter<U> await_transform(ShieldedCo<U>);
    template <typename... U>
    Awaiter<int> await_transform(CoGroup<U...>);
  };
  class [[clang::annotate("bedrock::ends_at_pause")]] Committed {
   public:
    Committed(Committed &&);
    ~Committed();
  };
  Co<Committed> Commit();
  Co<std::optional<Committed>> TryCommit();
  Co<int> Wait();
  ShieldedCo<Committed> Shielded(Co<Committed>);
  CoGroup<Committed, int> WhenAll(Co<Committed>, Co<int>);
  Committed Make();
  int Note(const Committed &, int = 0);
  }  // namespace co
  using namespace co;
)";

using EndsAtPauseTest = testing::TestWithParam<NamedInput<std::string_view>>;

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(EndsAtPauseTest, FindsJustTheMarkedLines) {
  EXPECT_THAT(UnlikeMarks("bedrock-ends-at-pause", kLibrary, GetParam().input),
              IsOkAndHolds(IsEmpty()));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Cases, EndsAtPauseTest,
    testing::Values(NamedInput<std::string_view>{"UsedBeforeTheNextPause", R"(
Co<int> F() {
  {
    const Committed done = co_await Commit();
    Note(done);
  }
  co_await Wait();
  Note(co_await Commit());
  Note(*co_await TryCommit(), 1);
  if (std::optional<Committed> done = co_await TryCommit(); true) Note(*done);
  for (int i = 0; i < co_await Wait(); ++i) {
    co_await Wait();
    Committed done = co_await Shielded(Commit());
  }
  Committed last = co_await Commit();
  co_return Note(last);
}
Co<Committed> Passes() { co_return co_await Commit(); }
Co<Committed> Returns() {
  Committed done = co_await Commit();
  co_return std::move(done);
}
template <typename T>
struct Base {};
struct ArgumentOfItsBase : Base<ArgumentOfItsBase> {};
struct HasOne {
  ArgumentOfItsBase value;
};
template <typename T>
struct Template {
  Co<int> F(T task) {
    Committed done = co_await Commit();
    co_return co_await task.Wait();
  }
};
void Plain(const Committed &done) { Committed made = Make(); }
auto Nested() {
  Committed done = Make();
  return [] -> Co<int> { co_return co_await Wait(); };
}
Co<int> HasOtherThings(int count) {
  using Number = int;
  static Number calls = 0;
  Number later;
  auto counts = [count]() -> Co<int> { co_return count; };
  co_return *new int(co_await counts());
}
Co<int> UsesItInALambda() {
  Committed done = co_await Commit();
  auto note = [&] { return Note(done); };
  co_return note();
}
)"},
                    NamedInput<std::string_view>{"AVariableOverAPause", R"(
Co<int> F(bool again) {
  Committed done = co_await Commit();  // HIT
  co_await Wait();
  co_return Note(done);
}
Co<int> InAnOptional() {
  auto done = co_await TryCommit();  // HIT
  co_return co_await Wait();
}
Co<int> InAnInnerScope(bool again) {
  Committed done = co_await Commit();  // HIT
  while (again) {
    if (again) co_await Wait();
  }
  co_return 0;
}
Co<int> OfTheSameDeclaration() {
  std::optional<Committed> one, two = co_await TryCommit();  // HIT
  co_return 0;
}
Co<int> OfAnIf() {
  if (auto done = co_await TryCommit(); true) co_await Wait();  // HIT
  co_return 0;
}
Co<int> OfASwitch(int which) {
  switch (which) {
    case 1:
      Committed done = Make();  // HIT
      co_await Wait();
  }
  co_return 0;
}
Co<int> OfALoop() {
  for (Committed &done : co_await TryCommit()) {  // HIT
    co_await Wait();
  }
  co_return 0;
}
Co<int> OfAGenerator() {
  Committed done = Make();  // HIT
  co_yield 1;
  co_return 0;
}
Co<int> AReferenceToATemporary() {
  const Committed &done = Make();  // HIT
  co_return co_await Wait();
}
Co<int> OnTheHeap(std::unique_ptr<int> other) {
  std::unique_ptr<Committed> done;  // HIT
  co_return co_await Wait();
}
Co<int> AnArray() {
  Committed done[1] = {Make()};  // HIT
  co_return co_await Wait();
}
auto ofALambda = []() -> Co<int> {
  Committed done = co_await Commit();  // HIT
  co_return co_await Wait();
};
template <typename T>
Co<int> OfATemplate() {
  T done = co_await Commit();  // HIT
  co_return co_await Wait();
}
Co<int> made = OfATemplate<Committed>();
)"},
                    NamedInput<std::string_view>{
                        "AValueInAnExpressionThatPauses", R"(
int Both(const Committed &, const Committed &);
Co<int> F() {
  Note(Make(), co_await Wait());  // HIT
  Both(co_await Commit(), co_await Commit());  // HIT
  Note(Make(), ({ co_await Wait(); }));  // HIT
  Note(Make(), ({ for (;;) { co_await Wait(); break; } 0; }));  // HIT
  Note(({ co_await Wait(); Make(); }));
  co_return 0;
}
Co<int> ThatWaitsForSeveral() {
  co_await WhenAll(Commit(), Wait());  // HIT
  co_return 0;
}
Co<Committed> ThatYields() {
  co_yield Make();  // HIT
  co_return Make();
}
)"},
                    NamedInput<std::string_view>{"WhatACoroutineIsGiven", R"(
Co<int> ByValue(Committed done) { co_return 0; }  // HIT
Co<int> ByReference(const Committed &done) { co_return 0; }  // HIT
Co<int> ByPointer(std::optional<Committed> *done) { co_return 0; }  // HIT
void Captures() {
  Committed done = Make();
  auto note = [&done]() -> Co<int> { co_return Note(done); };  // HIT
}
class [[clang::annotate("bedrock::ends_at_pause")]] Mine {
  Co<int> Method() { co_return 0; }  // HIT
  static Co<int> Static() { co_return 0; }
};
)"},
                    NamedInput<std::string_view>{"WhereNoPauseIsSeen", R"(
struct Keeper {
  int count;
  std::optional<Committed> done;  // HIT
};
struct [[clang::annotate("bedrock::ends_at_pause")]] Mine {
  Committed done;
};
struct Inherits : Mine {
  Mine other;
};
struct KeepsAnInheritor {
  Inherits done;  // HIT
};
template <typename T>
struct Box {
  T value;
};
template <int kSize>
struct Sized {};
struct KeepsOthers {
  Sized<3> sized;
  CancellableCo<Committed> task;
  std::coroutine_handle<Promise<Committed>> handle;
};
struct APromise {
  int get_return_object();
  std::optional<Committed> value;
};
struct KeepsABox {
  Box<Committed> done;  // HIT
};
template <typename F>
struct Result {
  decltype(F()()) value;  // HIT
};
Result<decltype([] { return Make(); })> *result = nullptr;
using Instantiated = decltype(result->value);
extern std::optional<Committed> global;  // HIT
void F() {
  static Committed kept = Make();  // HIT
  new Committed(Make());  // HIT
  Committed done = Make();
  auto keeps = [done = std::move(done)] {};  // HIT
}
)"},
                    NamedInput<std::string_view>{"AMarkThatNothingReads", R"(
struct [[clang::annotate("bedrock::ends_at_pauses")]] Misspelt {};  // HIT
struct [[clang::annotate("another")]] Another {};
struct [[clang::annotate("bedrock::lent")]] OfAnotherCheck {};
)"}),
    CaseName());

}  // namespace
}  // namespace bedrock
