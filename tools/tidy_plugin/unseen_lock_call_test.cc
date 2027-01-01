// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What bedrock-unseen-lock-call and clang together refuse, each line marked,
// and what they accept.
//
// No proof, and none tried: clang says what a program is made of.
#include <string>
#include <string_view>
#include <vector>

#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/case_name.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "tools/tidy_plugin/testonly/plugin_findings.h"

namespace bedrock {
namespace {

using ::testing::IsEmpty;

// Abseil's annotations, and stand-ins for what calls a function for another.
constexpr std::string_view kLibrary = R"(
#define NEEDS(...) __attribute__((exclusive_locks_required(__VA_ARGS__)))
#define NEEDS_SHARED(...) __attribute__((shared_locks_required(__VA_ARGS__)))
#define EXCLUDES(...) __attribute__((locks_excluded(__VA_ARGS__)))
#define GUARDED_BY(...) __attribute__((guarded_by(__VA_ARGS__)))
#define SAYS(...) __attribute__((assert_exclusive_lock(__VA_ARGS__)))
#define UNCHECKED __attribute__((no_thread_safety_analysis))
  namespace std {
  template <typename T>
  T &&move(T &t) noexcept;
  template <typename T>
  T &&forward(T &t) noexcept;
  template <typename F>
  void invoke(F &&) {}
  template <typename T>
  struct optional {};
  template <typename... T>
  struct tuple {};
  template <typename T, typename Less>
  struct set {};
  }  // namespace std
  namespace absl {
  class __attribute__((lockable)) Mutex;
  class Condition {
   public:
    template <typename T>
    explicit Condition(const T *) {}
    template <typename T>
    Condition(const T *, bool (T::*)() const) {}
    template <typename T>
    Condition(bool (*)(T *), T *) {}
  };
  class __attribute__((lockable)) Mutex {
   public:
    void Lock() __attribute__((exclusive_lock_function()));
    void Unlock() __attribute__((unlock_function()));
    void Await(const Condition &);
    void AwaitWithTimeout(const Condition &, int);
    void ReaderLockWhen(const Condition &)
        __attribute__((shared_lock_function()));
    const Mutex &operator!() const;
  };
  class __attribute__((scoped_lockable)) MutexLock {
   public:
    explicit MutexLock(Mutex &m) __attribute__((exclusive_lock_function(m)));
    MutexLock(Mutex &m, const Condition &)
        __attribute__((exclusive_lock_function(m)));
    ~MutexLock() __attribute__((unlock_function()));
  };
  class __attribute__((scoped_lockable)) ReaderMutexLock {
   public:
    ReaderMutexLock(Mutex &m, const Condition &)
        __attribute__((shared_lock_function(m)));
    ~ReaderMutexLock() __attribute__((unlock_function()));
  };
  class FunctionRef {
   public:
    template <typename F>
    FunctionRef(const F &) {}
    void operator()() const;
  };
  template <typename C>
  class Cleanup {
   public:
    Cleanup(C) {}
    ~Cleanup() {}
  };
  template <typename C>
  Cleanup(C) -> Cleanup<C>;
  template <typename F>
  bool c_all_of(int, F &&) {
    return true;
  }
  }  // namespace absl
  namespace bedrock {
  class CallerLocksRef {
   public:
    template <typename F>
    CallerLocksRef(const F &) {}
    void operator()() const;
  };
  }  // namespace bedrock
  using absl::Mutex;
  using absl::MutexLock;
)";

// A header of another project.
constexpr std::string_view kAnother = R"(
  template <typename T>
  struct AnotherRef {
    template <typename F>
    AnotherRef(const F &f) : call(f) {}
    void operator()() const __attribute__((exclusive_locks_required(T::lock)));
    absl::FunctionRef call;
  };
  template <typename F>
  void AnotherCalls(F f) {
    f();
  }
)";

using UnseenLockCallTest = testing::TestWithParam<NamedInput<std::string_view>>;

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(UnseenLockCallTest, FindsJustTheMarkedLines) {
  ASSERT_OK_AND_ASSIGN(std::vector<std::string> unlike,
                       UnlikeMarks("bedrock-unseen-lock-call,"
                                   "clang-diagnostic-thread-safety-analysis",
                                   kLibrary, GetParam().input, kAnother));
  EXPECT_THAT(unlike, IsEmpty());
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Cases, UnseenLockCallTest,
    testing::Values(
        NamedInput<std::string_view>{"WhatClangChecks", R"(
class C {
  void Needs() NEEDS(mutex_);
  void F() {
    MutexLock lock(mutex_);
    auto marked = [this]() NEEDS(mutex_) { ++count_; };
    marked();
    auto &same = marked;
    same();
    auto moved = std::move(marked);
    [&]() NEEDS(mutex_) { moved(); }();
    Needs();
    this->Needs();
  }
  Mutex mutex_;
  int count_ GUARDED_BY(mutex_);
};
void Takes(absl::FunctionRef);
void WithoutAMark() {
  Takes([] {});
  absl::Cleanup cleanup = [] {};
  void (*pointer)() = [] {};
}
struct Converts {
  operator int();
};
int converted = Converts();
)"},
        NamedInput<std::string_view>{"ALambdaThatIsPassedOn", R"(
void Takes(absl::FunctionRef);
template <typename F>
void Calls(F f) {
}
class C {
  void F() {
    auto marked = [this]() NEEDS(mutex_) { ++count_; };
    Takes(marked);  // HIT
    Takes([this]() NEEDS(mutex_) { ++count_; });  // HIT
    Takes([this]() NEEDS_SHARED(mutex_) {});  // HIT
    Takes([this]() NEEDS(!mutex_) {});  // HIT
    Takes([this]() EXCLUDES(mutex_) {});  // HIT
    Calls(marked);  // HIT
    Calls(&marked);  // HIT
    absl::c_all_of(1, marked);  // HIT
    std::invoke(marked);  // HIT
    absl::FunctionRef kept = marked;  // HIT
    absl::Cleanup cleanup = [this]() NEEDS(mutex_) { ++count_; };  // HIT
  }
  Mutex mutex_;
  int count_ GUARDED_BY(mutex_);
};
Mutex global;
void (*pointer)() = []() NEEDS(global) {};  // HIT
)"},
        NamedInput<std::string_view>{"ATemplateThatClangReads", R"(
Mutex global;
void Says() SAYS(global);
template <typename F>
void Calls(F &&f) {
  Says();
  f();
}
template <typename F>
void PassesOn(int, F f) {
  Calls(f);
}
struct Marked {
  void operator()() const NEEDS(global);
};
template <typename... F>
void CallsAll(F... f) {
  Says();
  (f(), ...);
}
template <int kTimes, typename F>
void Repeats(F f) {
  Calls(f);
}
struct NeverMade {
  void operator()() const NEEDS(global);
};
void Gives(const NeverMade &never_made) {
  auto marked = []() NEEDS(global) {};
  Calls(marked);
  Calls(never_made);
  CallsAll(marked, Marked());
  Repeats<2>(marked);
  Calls([]() NEEDS_SHARED(global) {});
  Calls(Marked());
  PassesOn(1, marked);
  auto calls = [](auto f) {
    Says();
    f();
  };
  calls(marked);
}
)"},
        NamedInput<std::string_view>{"ATemplateThatClangDoesNotRead",
                                     R"(
Mutex global;
struct Marked {
  void operator()() const NEEDS(global);
};
template <typename F>
void OnlyDeclared(F f);
template <typename F>
void MadeElsewhere(F f) {
  f();
}
extern template void MadeElsewhere(Marked);
template <typename F>
void Unchecked(F f) UNCHECKED {
  f();
}
template <typename F>
void UncheckedWithin(F f) {
  [&]() UNCHECKED { f(); }();
}
template <typename F>
void UncheckedGenericWithin(F f) {
  [&](auto) UNCHECKED { f(); }(1);
}
template <typename F>
void CallsAsItMakes(F f) {
  struct Made {
    explicit Made(F &f) { f(); }
  } made(f);
}
template <typename F>
void CallsAsItEnds(F f) {
  struct Ends {
    ~Ends() { f(); }
    F &f;
  } ends{f};
}
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wthread-safety-analysis"
template <typename F>
void WithoutTheWarning(F f) {
  f();
}
#pragma clang diagnostic pop
template <typename F>
struct Keeps {  // HIT
  explicit Keeps(F f);
  F f;
};
struct TakesAny {
  template <typename F>
  explicit TakesAny(F f) {
    f();
  }
};
template <typename F>
void Ignores(F &&) {}  // HIT
template <typename... F>
void IgnoresAll(F...) {}
template <typename T>
struct Undefined;
struct Ends {
  void operator()() const NEEDS(global);
  ~Ends() NEEDS(global);
};
void GivesUndefined(Undefined<Marked> &undefined) {  // HIT
  Ignores(undefined);  // HIT
}
void Gives(const Ends &ends, Mutex &mine) {
  auto marked = []() NEEDS(global) {};
  OnlyDeclared(Marked());  // HIT
  MadeElsewhere(Marked());  // HIT
  Unchecked(marked);  // HIT
  UncheckedWithin(marked);  // HIT
  UncheckedGenericWithin(marked);  // HIT
  CallsAsItMakes(marked);  // HIT
  CallsAsItEnds(marked);  // HIT
  WithoutTheWarning(marked);  // HIT
  AnotherCalls(marked);  // HIT
  Keeps<Marked> keeps{Marked()};  // HIT
  TakesAny any{marked};  // HIT
  Ignores(&marked);  // HIT
  Ignores([]() NEEDS(!global) {});  // HIT
  Ignores([]() EXCLUDES(global) {});  // HIT
  Ignores([&]() NEEDS(mine) {});  // HIT
  Ignores(ends);  // HIT
  Ignores(std::optional<Marked>());  // HIT
  IgnoresAll(1, [&]() NEEDS(mine) {});  // HIT
}
)"},
        // What the check leaves to clang, clang refuses.
        NamedInput<std::string_view>{"ATemplateWithoutTheLock", R"(
Mutex global;
template <typename F>
void Calls(F f) {
  f();  // HIT
}
template <typename F>
void ByReference(F &&f) {
  f();  // HIT
}
template <typename F>
void CallsWithin(F f) {
  [&] { f(); }();  // HIT
}
template <typename F>
void CallsInAGeneric(F f) {
  [&](auto) { f(); }(1);  // HIT
}
template <typename F>
auto Returns(F f) {
  return f();  // HIT
}
void Gives() {
  auto marked = []() NEEDS(global) {};
  Calls(marked);
  ByReference(marked);
  CallsWithin(marked);
  CallsInAGeneric(marked);
  Returns(marked);
  [](auto f) { f(); }(marked);  // HIT
}
)"},
        NamedInput<std::string_view>{"AFunctionThatATemplatePassesOn",
                                     R"(
Mutex global;
struct Holds {
  absl::FunctionRef function;
};
template <typename F>
void Invokes(F f) {
  std::invoke(f);  // HIT
}
template <typename F>
void Forwards(F &&f) {
  [&] { std::invoke(std::move(f)); }();  // HIT
}
template <typename F>
void GivesToAnAlgorithm(F f) {
  absl::c_all_of(1, f);  // HIT
}
template <typename F>
void Erases(F f) {
  absl::FunctionRef kept = f;  // HIT
  Holds holds{f};  // HIT
  void (*pointer)() = f;  // HIT
}
template <typename F>
void Contains(F f) {
  std::optional<F> kept;  // HIT
}
template <typename F>
void GivesToAnother(F f) {
  AnotherCalls(f);  // HIT
}
template <typename F>
void Calls(F f) {
  Invokes(f);
}
void Gives() {
  auto marked = []() NEEDS(global) {};
  Invokes(marked);
  Forwards(marked);
  GivesToAnAlgorithm(marked);
  Erases(marked);
  Contains(marked);
  GivesToAnother(marked);
  Calls(marked);
}
)"},
        NamedInput<std::string_view>{"AConditionOfTheMutex", R"(
class C {
  void F(C &other) {
    auto marked = [this]() NEEDS(mutex_) { return count_ > 0; };
    mutex_.Await(absl::Condition(&marked));
    MutexLock lock(mutex_, absl::Condition(&marked));
    other_.Await(absl::Condition(&marked));  // HIT
    other.mutex_.Await(absl::Condition(&marked));  // HIT
    MutexLock second(other_, absl::Condition(&marked));  // HIT
    absl::Condition kept(&marked);  // HIT
    auto reads = [this]() NEEDS_SHARED(mutex_) { return count_ > 0; };
    mutex_.Await(absl::Condition(&reads));
    mutex_.AwaitWithTimeout(absl::Condition(&marked), 5);
    mutex_.Await(kept);
    mutex_.Await(absl::Condition(&IsGood, &other));
    mutex_.Await(absl::Condition(&IsGood, this));
    mutex_.ReaderLockWhen(absl::Condition(&marked));  // HIT
    absl::ReaderMutexLock third(mutex_, absl::Condition(&marked));  // HIT
    mutex_.Await(absl::Condition(this, &C::Positive));
    other_.Await(absl::Condition(this, &C::Positive));  // HIT
    mutex_.Await(absl::Condition(&other, &C::Positive));  // HIT
    auto absent = [this]() NEEDS(!mutex_) { return true; };
    mutex_.Await(absl::Condition(&absent));  // HIT
    auto both = [this]() NEEDS(mutex_, other_) { return true; };
    mutex_.Await(absl::Condition(&both));  // HIT
  }
  void Shares() {
    auto reads = [this]() NEEDS_SHARED(mutex_) { return count_ > 0; };
    mutex_.ReaderLockWhen(absl::Condition(&reads));
    mutex_.Unlock();
    absl::ReaderMutexLock shared(mutex_, absl::Condition(&reads));
  }
  static bool IsGood(C *);
  bool Positive() const NEEDS(mutex_);
  Mutex mutex_;
  Mutex other_;
  int count_ GUARDED_BY(mutex_);
};
)"},
        NamedInput<std::string_view>{"ATypeWhoseCallHasTheSameMark",
                                     R"(
Mutex may_wait;
Mutex another;
class DiskRef {
 public:
  explicit DiskRef(absl::FunctionRef call);
  void operator()() const NEEDS(!may_wait);
};
void Takes(const DiskRef &call) NEEDS(!may_wait) {
  call();
  DiskRef copy = call;
}
void TakesAny(absl::FunctionRef);
struct Marked {
  void operator()() const NEEDS(!may_wait);
};
struct MarkedOtherwise {
  void operator()() const NEEDS(!another);
};
struct Inherits : MarkedOtherwise {};
struct Uses : MarkedOtherwise {
  using MarkedOtherwise::operator();
};
struct Unknown;
void G(Unknown &unknown) NEEDS(!may_wait) {
  Takes(DiskRef(Marked()));
  Takes(DiskRef(Inherits()));  // HIT
  Takes(DiskRef(Uses()));  // HIT
  Takes(DiskRef(unknown));
  auto marked = []() NEEDS(!may_wait) {};
  auto *same = &marked;
  Takes(DiskRef(*same));
}
void F() NEEDS(!may_wait) {
  Takes(DiskRef([]() NEEDS(!may_wait) {}));
  Takes(DiskRef([]() EXCLUDES(may_wait) {}));
  Takes(DiskRef([]() NEEDS(may_wait) {}));  // HIT
  Takes(DiskRef([]() NEEDS(!another) {}));  // HIT
  DiskRef call([] {});
  TakesAny(call);  // HIT
}
)"},
        NamedInput<std::string_view>{"ATypeThatKeepsWhatATemplateGets",
                                     R"(
Mutex global;
Mutex another;
struct Named {
  static Mutex lock;
};
template <typename R>
class Ref {
 public:
  template <typename F>
  Ref(const F &call) : call_(call), calls_(0) {}
  template <typename F>
  Ref(int calls, F &&call) : call_(std::forward<F>(call)), calls_(calls) {}
  R operator()() const NEEDS(global) { return call_(); }

 private:
  absl::FunctionRef call_;
  int calls_;
};
void Takes(Ref<void> call) NEEDS(global) { call(); }
struct Marked {
  void operator()() const NEEDS(global);
};
struct Ends {
  void operator()() const NEEDS(global);
  ~Ends() NEEDS(global);
};
struct OfAnotherLock {
  template <typename F>
  explicit OfAnotherLock(const F &call) : call_(call) {}  // HIT
  void operator()() const NEEDS(another);
  absl::FunctionRef call_;
};
struct OnlyDeclared {
  template <typename F>
  explicit OnlyDeclared(const F &call);
  void operator()() const NEEDS(global);
};
struct Runs {
  template <typename F>
  explicit Runs(const F &call) {
    std::invoke(call);  // HIT
  }
  void operator()() const NEEDS(global);
};
struct RunsUnchecked {
  template <typename F>
  explicit RunsUnchecked(const F &call) UNCHECKED : call_(call) {
    call();
  }
  void operator()() const NEEDS(global);
  absl::FunctionRef call_;
};
struct RunsUncheckedWithin {
  template <typename F>
  explicit RunsUncheckedWithin(const F &call) : call_(call) {
    [&]() UNCHECKED { call(); }();
  }
  void operator()() const NEEDS(global);
  absl::FunctionRef call_;
};
struct RunsInAMember {
  struct Runner {
    template <typename F>
    explicit Runner(const F &) {}
  };
  template <typename F>
  explicit RunsInAMember(const F &call) : runner_(call) {}  // HIT
  void operator()() const NEEDS(global);
  Runner runner_;
};
struct RunsInItsBase : RunsInAMember::Runner {
  template <typename F>
  explicit RunsInItsBase(const F &call) : Runner(call) {}  // HIT
  void operator()() const NEEDS(global);
};
Marked Make();
void Gives(const Ends &ends, Marked (*make)()) NEEDS(global) {
  auto marked = []() NEEDS(global) {};
  Takes(marked);
  Takes(Marked());
  Takes(Make());
  Takes(make());
  Takes([]() NEEDS(global) {});
  Takes({1, marked});
  Takes({1, Marked()});
  Takes(ends);  // HIT
  OfAnotherLock other(marked);  // HIT
  OnlyDeclared declared((Marked()));  // HIT
  Runs runs(marked);
  RunsInAMember runner(marked);
  RunsInItsBase base(marked);
  RunsUnchecked unchecked(marked);  // HIT
  RunsUncheckedWithin within(marked);  // HIT
  AnotherRef<Named> of_another([]() NEEDS(Named::lock) {});  // HIT
}
)"},
        NamedInput<std::string_view>{"ByWhatGuardsTheObject", R"(
struct Database {
  void Transaction(bedrock::CallerLocksRef);
  void Read(absl::FunctionRef);
  void Get(int);
};
class C {
  void F(C &other) NEEDS(mutex_) {
    db_.Transaction([this]() NEEDS(mutex_) { ++count_; });
    db_.Transaction([this]() NEEDS(other_) {});  // HIT
    db_.Transaction([this]() NEEDS(!mutex_) {});  // HIT
    db_.Read([this]() NEEDS(mutex_) {});  // HIT
    db_.Get(1);
    // One of its two locks is enough to read it.
    both_.Transaction([this]() NEEDS(mutex_) {});  // HIT
    other.db_.Transaction([this]() NEEDS(mutex_) {});  // HIT
    other.db_.Transaction([&]() NEEDS(other.mutex_) {});
    free_.Transaction([this]() NEEDS(mutex_) {});  // HIT
  }
  Mutex mutex_;
  Mutex other_;
  Database db_ GUARDED_BY(mutex_);
  Database free_;
  Database both_ GUARDED_BY(mutex_, other_);
  int count_ GUARDED_BY(mutex_);
};
)"},
        NamedInput<std::string_view>{"AFunctionByItsName", R"(
Mutex global;
void Marked() NEEDS(global);
void Plain();
void (*pointer)() = Marked;  // HIT
void (*plain)() = Plain;
class C {
  void Method() NEEDS(mutex_);
  void Absent() NEEDS(!mutex_);
  void Excluded() EXCLUDES(mutex_);
  static constexpr auto kMethod = &C::Method;  // HIT
  void F() {
    auto absent = &C::Absent;  // HIT
    [] { auto absent = &C::Absent; }();  // HIT
  }
  friend struct Another;
  Mutex mutex_;
};
// It could not know that it holds the lock.
template <auto kMethod>
void Calls(C &c) {
  (c.*kMethod)();
}
struct Another {
  void F(C &c) {
    auto absent = &C::Absent;
    auto excluded = &C::Excluded;
    auto method = &C::Method;  // HIT
    Calls<&C::Absent>(c);
  }
};
)"},
        NamedInput<std::string_view>{"AClassThatALibraryUses", R"(
Mutex global;
struct Less {
  bool operator()(int, int) const NEEDS(global);
};
struct Ends {
  ~Ends() NEEDS(global);
};
struct EndsWithItsOwn {
  ~EndsWithItsOwn() NEEDS(!mutex);
  Mutex mutex;
};
struct C {
  std::set<int, Less> set;  // HIT
  std::optional<Ends> ends;  // HIT
  std::optional<EndsWithItsOwn> own;
  std::tuple<int, Ends> several;  // HIT
  std::tuple<int> plain;
  std::optional<struct Unknown> *unknown;
};
std::optional<MutexLock> lock;  // HIT
)"},
        NamedInput<std::string_view>{"AnOverride", R"(
Mutex global;
struct Base {
  virtual void Unmarked();
  virtual void Marked() NEEDS(global);
  virtual void Plain();
};
struct Derived : Base {
  void Unmarked() NEEDS(global) override;  // HIT
  void Marked() NEEDS(global) override;
  void Plain() override;
};
struct WithALock : Base {
  void Unmarked() NEEDS(!mutex) override;
  void Plain() NEEDS(mutex) override;  // HIT
  Mutex mutex;
};
)"}),
    CaseName());

}  // namespace
}  // namespace bedrock
