// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What bedrock-constructor-locks refuses, each line marked, and what it
// accepts.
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

// Abseil's annotations, a mutex, and what takes locks that are not the
// object's own.
constexpr std::string_view kLibrary = R"(
#define NEEDS(...) __attribute__((exclusive_locks_required(__VA_ARGS__)))
#define NEEDS_SHARED(...) __attribute__((shared_locks_required(__VA_ARGS__)))
#define EXCLUDES(...) __attribute__((locks_excluded(__VA_ARGS__)))
#define TAKES(...) __attribute__((exclusive_lock_function(__VA_ARGS__)))
#define ENDS(...) __attribute__((unlock_function(__VA_ARGS__)))
#define GUARDED_BY(x) __attribute__((guarded_by(x)))
#define PT_GUARDED_BY(x) __attribute__((pt_guarded_by(x)))
  class __attribute__((lockable)) Mutex {
   public:
    void Lock() TAKES();
    void Unlock() ENDS();
    const Mutex &operator!() const;
  };
  class __attribute__((scoped_lockable)) MutexLock {
   public:
    explicit MutexLock(Mutex &m) TAKES(m);
    ~MutexLock() ENDS();
  };
  template <typename T>
  struct Pointer {
    T *operator->() const;
    T &operator*() const;
    T &operator*(int) const;
    T &operator[](int) const;
  };
  inline Mutex global;
  inline Mutex other;
  void Needs() NEEDS(global);
  void Forbids() NEEDS(!global);
  void Excludes() EXCLUDES(global);
  void Reads() NEEDS_SHARED(global);
  void NeedsPointee(Mutex *mutex) NEEDS(*mutex);
  void NeedsPointee(Pointer<Mutex> &mutex) NEEDS(*mutex);
  void ForbidsPointee(Mutex *mutex) NEEDS(!mutex);
  void ForbidsPointee(Pointer<Mutex> &mutex) NEEDS(!*mutex);
  struct Ends {
    ~Ends() NEEDS(global);
  };
  struct Shared {
    void Needs() NEEDS(mutex);
    void Absent() NEEDS(!mutex);
    Mutex mutex;
    int count GUARDED_BY(mutex);
  };
  struct Gives {
    Mutex &Lock();
    Shared &At(int);
    Shared &First();
    void Needs() NEEDS(Lock());
  };
)";

using ConstructorLocksTest =
    testing::TestWithParam<NamedInput<std::string_view>>;

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(ConstructorLocksTest, FindsJustTheMarkedLines) {
  EXPECT_THAT(
      UnlikeMarks("bedrock-constructor-locks", kLibrary, GetParam().input),
      IsOkAndHolds(IsEmpty()));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Cases, ConstructorLocksTest,
    testing::Values(NamedInput<std::string_view>{"WithTheSameMark", R"(
struct A {
  A() NEEDS(global) { Needs(); }
  explicit A(int) NEEDS(!global) {
    Forbids();
    Excludes();
  }
  explicit A(Shared &shared) NEEDS(shared.mutex) {
    shared.Needs();
    ++shared.count;
  }
  explicit A(char) NEEDS(global) { Reads(); }
  explicit A(Gives &gives) NEEDS(gives.Lock()) { gives.Needs(); }
  explicit A(Mutex *mutex) NEEDS(mutex) { NeedsPointee(mutex); }
  A(Mutex *mutex, int) NEEDS(!mutex) { ForbidsPointee(mutex); }
  explicit A(Pointer<Mutex> &mutex) NEEDS(*mutex) { NeedsPointee(mutex); }
  A(Shared &shared, int) NEEDS(shared.mutex) {
    (&shared)->Needs();
    auto needs = [&]() NEEDS(shared.mutex) { ++shared.count; };
    needs();
  }
  ~A() NEEDS(!global);
};
A::~A() { Forbids(); }
struct Member {
  ~Member() NEEDS(global) {}
  Ends ends;
};
void F() { Needs(); }
// As clang has it for a method.
struct AsksNothing {
  AsksNothing() { Excludes(); }
  explicit AsksNothing(Shared &shared) { shared.Absent(); }
};
template <typename T>
struct Template {
  Template() { Needs(); }
  ~Template() {
    Needs();
    delete value;
  }
  T *value;
};
template <typename T>
struct Parts {
  Ends ends;
};
)"},
                    NamedInput<std::string_view>{"ACallWithoutTheMark", R"(
struct Statics {
  static void Needs() NEEDS(global);
};
struct A {
  A() { Needs(); }  // HIT
  explicit A(int) { Forbids(); }  // HIT
  explicit A(char) NEEDS(global) { Excludes(); }  // HIT
  explicit A(long) NEEDS(other) { Needs(); }  // HIT
  explicit A(bool) NEEDS(!global) { Needs(); }  // HIT
  explicit A(short) EXCLUDES(global) { Forbids(); }  // HIT
  explicit A(double) NEEDS_SHARED(global) { Excludes(); }  // HIT
  explicit A(float) { Statics::Needs(); }  // HIT
  explicit A(void (*call)()) { call(); }
  explicit A(Pointer<Mutex> &mutex) { ForbidsPointee(mutex); }  // HIT
  explicit A(Shared &a, Shared &b) NEEDS(a.mutex) {
    a.Needs();
    b.Needs();  // HIT
  }
  ~A() {
    if (true) Needs();  // HIT
    auto later = [] { Needs(); };
  }
};
int Value() NEEDS(global);
struct InAnInitializer {
  InAnInitializer() : a(Value()) {}  // HIT
  int a;
};
struct InACapture {
  InACapture() { auto later = [a = Value()] {}; }  // HIT
};
void Defaults(int a = Value());  // HIT
struct InADefaultArgument {
  InADefaultArgument() { Defaults(); }
};
struct InADefault {
  InADefault() {}
  int a = Value();  // HIT
};
)"},
                    NamedInput<std::string_view>{"AnInheritedConstructor", R"(
struct Base {
  Base();
  explicit Base(int) NEEDS(global);
  explicit Base(char) NEEDS(!global);
  explicit Base(Shared &shared) NEEDS(shared.mutex);
  explicit Base(long);
};
struct OfAnInt : Base {
  using Base::Base;  // HIT
};
struct OfAChar : Base {
  using Base::Base;  // HIT
};
struct OfAnother : Base {
  using Base::Base;  // HIT
};
struct OfALong : Base {
  using Base::Base;
};
struct Unused : Base {
  using Base::Base;
};
void F(Shared &shared) {
  OfAnInt of_an_int(1);
  OfAChar of_a_char('a');
  OfAnother of_another(shared);
  OfALong of_a_long(1L);
}
)"},
                    NamedInput<std::string_view>{"ItsOwnLock", R"(
class A {
 public:
  A() : inner_() {
    Needs();
    Absent();
    ++count_;
    ++inner_.count;
    Shared local;
    local.Needs();
    auto needs = [this]() NEEDS(mutex_) { ++count_; };
    needs();
  }
  explicit A(int) { MutexLock lock(mutex_); }
  explicit A(char) {
    MutexLock lock(mutex_);
    Absent();  // HIT
  }
  explicit A(long) {
    Absent();
    MutexLock lock(mutex_);
  }
  explicit A(bool) {
    for (;;) {
      Absent();  // HIT
      MutexLock lock(mutex_);
    }
  }
  explicit A(short) {
  again:
    Absent();  // HIT
    mutex_.Lock();
    goto again;
  }
  ~A() {
    mutex_.Lock();
    Excluded();  // HIT
    mutex_.Unlock();
  }

 private:
  void Needs() NEEDS(mutex_);
  void Absent() NEEDS(!mutex_);
  void Excluded() EXCLUDES(mutex_);
  Mutex mutex_;
  int count_ GUARDED_BY(mutex_);
  Shared inner_;
};
)"},
                    NamedInput<std::string_view>{"ALockOfAnother", R"(
Shared &Find();
struct Two {
  Shared one;
  Shared another;
};
struct A {
  A() { MutexLock lock(global); }  // HIT
  explicit A(int) NEEDS(global) { MutexLock lock(global); }  // HIT
  explicit A(Shared &shared) { shared.mutex.Lock(); }  // HIT
  explicit A(Shared *shared) : pointer(shared) {
    pointer->Needs();  // HIT
    (*smart).Needs();  // HIT
    smart->Needs();  // HIT
    pointer->mutex.Lock();  // HIT
    this->all.Lock();  // HIT
  }
  // Nothing says which lock these are.
  A(Shared *many, Gives &gives, Shared &(Gives::*pick)()) NEEDS(global) {
    many[0].Needs();  // HIT
    (*many).Needs();  // HIT
    (many++)->Needs();  // HIT
    smart[0].Needs();  // HIT
    (smart * 2).Needs();  // HIT
    gives.At(1).Needs();  // HIT
    gives.First().Needs();  // HIT
    (gives.*pick)().Needs();  // HIT
    Find().Needs();  // HIT
  }
  explicit A(Two &two) {
    auto &[one, another] = two;
    one.Needs();  // HIT
  }
  static Mutex all;
  Shared *pointer;
  Pointer<Shared> smart;
};
class __attribute__((scoped_lockable)) Scope {
 public:
  explicit Scope(Mutex &mutex) TAKES(mutex) : mutex_(mutex) { mutex.Lock(); }
  ~Scope() ENDS() { mutex_.Unlock(); }

 private:
  Mutex &mutex_;
};
)"},
                    NamedInput<std::string_view>{"WhatAnotherLockGuards", R"(
int shared GUARDED_BY(global);
int *pointee PT_GUARDED_BY(global);
struct A {
  A() { ++shared; }  // HIT
  explicit A(int) NEEDS(global) { ++shared; }
  explicit A(char) { ++*pointee; }  // HIT
  explicit A(Shared &other) { ++other.count; }  // HIT
  ~A() { --count; }  // HIT
  static int count GUARDED_BY(global);
};
)"},
                    NamedInput<std::string_view>{"TheEndOfAPart", R"(
struct Member {
  ~Member() {}  // HIT
  Ends ends;
};
struct Base : Ends {  // HIT
};
struct Array {  // HIT
  Ends ends[2];
};
Ends Make();
struct Unknown;
struct A {
  A() { Ends ends; }  // HIT
  explicit A(int) { Make(); }  // HIT
  explicit A(Ends *ends) { delete ends; }  // HIT
  explicit A(Ends &ends) { Ends &same = ends; }
  explicit A(char) { using Same = Ends; }
  explicit A(Unknown *unknown) { delete unknown; }
};
)"}),
    CaseName());

}  // namespace
}  // namespace bedrock
