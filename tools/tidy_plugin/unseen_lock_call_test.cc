// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What bedrock-unseen-lock-call refuses, each line marked, and what it accepts.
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

// Abseil's annotations, and stand-ins for what calls a function for another.
constexpr std::string_view kLibrary = R"(
#define NEEDS(...) __attribute__((exclusive_locks_required(__VA_ARGS__)))
#define NEEDS_SHARED(...) __attribute__((shared_locks_required(__VA_ARGS__)))
#define EXCLUDES(...) __attribute__((locks_excluded(__VA_ARGS__)))
#define GUARDED_BY(...) __attribute__((guarded_by(__VA_ARGS__)))
  namespace std {
  template <typename T>
  T &&move(T &t) noexcept;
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

using UnseenLockCallTest = testing::TestWithParam<NamedInput<std::string_view>>;

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(UnseenLockCallTest, FindsJustTheMarkedLines) {
  EXPECT_THAT(
      UnlikeMarks("bedrock-unseen-lock-call", kLibrary, GetParam().input),
      IsOkAndHolds(IsEmpty()));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Cases, UnseenLockCallTest,
    testing::Values(NamedInput<std::string_view>{"WhatClangChecks", R"(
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
    mutex_.ReaderLockWhen(absl::Condition(&reads));
    mutex_.ReaderLockWhen(absl::Condition(&marked));  // HIT
    absl::ReaderMutexLock shared(mutex_, absl::Condition(&reads));
    absl::ReaderMutexLock third(mutex_, absl::Condition(&marked));  // HIT
    mutex_.Await(absl::Condition(this, &C::Positive));
    other_.Await(absl::Condition(this, &C::Positive));  // HIT
    mutex_.Await(absl::Condition(&other, &C::Positive));  // HIT
    auto absent = [this]() NEEDS(!mutex_) { return true; };
    mutex_.Await(absl::Condition(&absent));  // HIT
    auto both = [this]() NEEDS(mutex_, other_) { return true; };
    mutex_.Await(absl::Condition(&both));  // HIT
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
