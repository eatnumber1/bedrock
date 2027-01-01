// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What bedrock-unstable-element refuses, each line marked, and what it accepts.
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

// Abseil's and the standard library's containers as far as their types go, and
// a coroutine.
constexpr std::string_view kLibrary = R"(
  namespace std {
  template <typename T>
  struct allocator {};
  template <typename T, typename A = allocator<T>>
  struct vector {
    T &operator[](int);
    const T &operator[](int) const;
    T &back();
    T *begin();
    T *end();
  };
  template <typename C>
  struct basic_string {
    const C *data() const;
    int size() const;
  };
  using string = basic_string<char>;
  template <typename C>
  struct basic_string_view {
    basic_string_view();
    basic_string_view(const C *);
    basic_string_view(const basic_string<C> &);
  };
  using string_view = basic_string_view<char>;
  template <typename T>
  struct optional {
    optional();
    optional(const T &);
  };
  template <typename T>
  struct unique_ptr {
    T *get() const;
    T &operator*() const;
    T *operator->() const;
  };
  template <typename T>
  struct shared_ptr {
    T *get() const;
    T &operator*() const;
    T *operator->() const;
  };
  template <typename A, typename B>
  struct pair {
    A first;
    B second;
  };
  template <typename... T>
  struct tuple {};
  template <typename T, int kSize>
  struct array {
    T &operator[](int);
  };
  // One that the check does not know.
  template <typename T>
  struct stride {};
  template <typename T>
  struct reference_wrapper {
    reference_wrapper(T &);
  };
  }  // namespace std
  namespace absl {
  template <typename P>
  struct raw_hash_set {
    struct iterator {
      P *operator->() const;
      P &operator*() const;
    };
    iterator find(int) const;
    iterator begin() const;
    iterator end() const;
  };
  template <typename K, typename V>
  struct flat_hash_map : raw_hash_set<std::pair<const K, V>> {
    V &operator[](K);
  };
  template <typename K>
  struct flat_hash_set : raw_hash_set<K> {};
  template <typename P, typename R>
  struct btree_iterator {
    R *operator->() const;
    R &operator*() const;
  };
  template <typename K, typename V>
  struct btree_map {
    btree_iterator<K, std::pair<const K, V>> find(K) const;
  };
  template <typename T>
  struct StatusOr {
    StatusOr(const T &);
  };
  template <typename T>
  struct Span {
    Span(std::vector<T> &);
  };
  template <typename F>
  struct FunctionRef;
  template <typename R, typename... A>
  struct FunctionRef<R(A...)> {
    template <typename F>
    FunctionRef(const F &);
    R operator()(A...) const;
  };
  }  // namespace absl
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
  }  // namespace std
  namespace co {
  template <typename T>
  struct Co {
    struct promise_type;
    std::coroutine_handle<promise_type> handle;
    struct promise_type {
      Co get_return_object();
      std::suspend_always initial_suspend() noexcept;
      std::suspend_always final_suspend() noexcept;
      void return_value(T);
      void unhandled_exception();
    };
  };
  }  // namespace co
)";

using UnstableElementTest =
    testing::TestWithParam<NamedInput<std::string_view>>;

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(UnstableElementTest, FindsJustTheMarkedLines) {
  EXPECT_THAT(
      UnlikeMarks("bedrock-unstable-element", kLibrary, GetParam().input),
      IsOkAndHolds(IsEmpty()));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Cases, UnstableElementTest,
    testing::Values(NamedInput<std::string_view>{"AnElementIsLent", R"(
struct File {
  int fd;
  std::string name;
};

struct Found {
  File &file;
  int count;
};
struct FoundMore : Found {};
class Table {
 public:
  File *FileOf(int id) { return &files_.find(id)->second; }  // HIT
  File &Add(int id) { return files_[id]; }  // HIT
  absl::StatusOr<Found> Find(int id) { return Found{files_[id], 1}; }  // HIT
  const File *Sorted(int id) const { return &sorted_.find(id)->second; }  // HIT
  absl::flat_hash_map<int, File>::iterator At(int id) {  // HIT
    return files_.find(id);
  }
  auto SortedAt(int id) { return sorted_.find(id); }  // HIT
  std::optional<std::reference_wrapper<const int>> HeldOf(int id) {  // HIT
    return std::reference_wrapper<const int>(files_[id].fd);
  }
  std::string_view NameOf(int id) { return files_[id].name; }  // HIT
  absl::Span<File> All() { return list_; }  // HIT
  std::pair<int, File *> Both() { return {1, &list_.back()}; }  // HIT
  void *Untyped() { return &list_.back(); }  // HIT
  const int &Key() const { return *keys_.find(1); }  // HIT
  auto Captures() {  // HIT
    File &file = list_[0];
    return [&file] { return file.fd; };
  }
  co::Co<File *> Later();
  File &operator[](int at) { return list_[at]; }  // HIT
  void Into(int id, File *&file) { file = &files_[id]; }  // HIT
  void Into(int id, File **file) { *file = &files_[id]; }  // HIT
  File *Outside(int id);
  File *ByHelper(int id) { return Private(id); }  // HIT
  FoundMore More(int id) { return {files_[id], 1}; }  // HIT
  File *const *Raw() { return Pointers(list_); }  // HIT
  std::stride<File *> Steps() { return Steps(list_); }  // HIT
  std::stride<std::optional<File>> Others() { return Others(list_); }  // HIT
  File *ByFriend() { return FileIn(*this); }  // HIT
  File *InALambda() {  // HIT
    return [this] { return &list_[0]; }();
  }
  File *InACapture() {  // HIT
    return [found = &list_[0]] { return found; }();
  }
  static File *const *Pointers(std::vector<File> &);
  static std::stride<File *> Steps(std::vector<File> &);
  static std::stride<std::optional<File>> Others(std::vector<File> &);
  friend File *FileIn(Table &);
  File *ByVariable(int id) {  // HIT
    File *found = nullptr;
    Each([&](File &file) { found = &file; });
    return found;
  }
  void Each(absl::FunctionRef<void(File &)>);

 private:
  File *Private(int id) { return &files_[id]; }
  absl::flat_hash_map<int, File> files_;
  absl::btree_map<int, File> sorted_;
  absl::flat_hash_set<int> keys_;
  std::vector<File> list_;
};
File *Table::Outside(int id) { return &files_[id]; }  // HIT
co::Co<File *> Table::Later() {  // HIT
  co_return &list_.back();
}
)"},
                    NamedInput<std::string_view>{"WhereTheContainerIs", R"(
struct File {
  int fd;
  std::string name;
};

struct State {
  std::vector<File> files;
};
class InAMember {
 public:
  File &First() { return state_.files[0]; }  // HIT
  File &Second() { return pointer_->files[0]; }  // HIT

 private:
  State state_;
  std::unique_ptr<State> pointer_;
};
class Base {
 protected:
  File &Protected() { return files_[0]; }
  std::vector<File> files_;
};
namespace bedrock {
// A container, too. Who has one must not lend from it.
template <typename K, typename V>
class SteadyMap {
 public:
  V *Find(const K &key) { return &table_.find(key)->second; }

 private:
  absl::flat_hash_map<K, V> table_;
};
template <typename T>
class Sharded {
 public:
  struct Shard {
    T value;
  };
  Shard &Of(int key) { return shards_[key]; }

 private:
  std::array<Shard, 2> shards_;
};
class NoContainer {
 public:
  File &First() { return files_[0]; }  // HIT

 private:
  std::vector<File> files_;
};
}  // namespace bedrock
class InASteadyMap {
 public:
  File *First() { return files_.Find(1); }  // HIT
  const bedrock::SteadyMap<int, File> &Whole() { return files_; }  // HIT

 private:
  bedrock::SteadyMap<int, File> files_;
};
class InAShard {
 public:
  File *First() { return files_.Of(1).value.Find(1); }  // HIT
  int Count() { return files_.Of(1).value.Find(1)->fd; }

 private:
  bedrock::Sharded<bedrock::SteadyMap<int, File>> files_;
};
class Lists {
 public:
  std::vector<File> &All() { return files_; }

 private:
  std::vector<File> files_;
};
class OfALentList {
 public:
  File &First() { return lists_.All()[0]; }  // HIT

 private:
  Lists lists_;
};
class Derived : Base {
 public:
  File &First() { return files_[0]; }  // HIT
  File &Second() { return Protected(); }  // HIT
};
template <typename T>
class Template {
 public:
  T &First() { return values_[0]; }  // HIT

 private:
  std::vector<T> values_;
};
File &first = Template<File>().First();
class Is : public std::vector<File> {};  // HIT
class IsATable : absl::flat_hash_map<int, int> {};  // HIT
class InSeveral {
 public:
  File &First() { return arrays_[1][0]; }  // HIT
  File &Second() { return both_.first.files[0]; }  // HIT

 private:
  std::vector<File> arrays_[2];
  std::pair<State, State> both_;
};
struct Odd {
  std::allocator<int> allocator;
  std::string_view view;
};
struct Unseen;
class InAnElement {
 public:
  File *First() { return Of(tuples_); }  // HIT
  File &Second() { return rows_[0][1]; }  // HIT
  Odd &Third() { return odd_[0]; }  // HIT
  std::optional<Unseen> &Fourth() { return unseen_[0]; }  // HIT

 private:
  static File *Of(std::vector<std::tuple<int, File>> &);
  std::vector<std::tuple<int, File>> tuples_;
  std::vector<std::array<File, 2>> rows_;
  std::vector<Odd> odd_;
  std::vector<std::optional<Unseen>> unseen_;
};
class Nested {
 public:
  std::vector<int> &Row(int at) { return rows_[at]; }  // HIT
  int *Cell(int at) { return &rows_[at][at]; }  // HIT

 private:
  std::vector<std::vector<int>> rows_;
};
class Inheritors {
 public:
  State &First() { return list_[0]; }  // HIT

 private:
  struct More : State {};
  std::vector<More> list_;
};
)"},
                    NamedInput<std::string_view>{"AWholeTable", R"(
class Files {
 public:
  const absl::flat_hash_map<int, int> &late() const { return late_; }  // HIT
  const absl::flat_hash_set<int> *Writing() const { return &writing_; }  // HIT
  const std::vector<int> &parts() const { return parts_; }
  absl::flat_hash_set<int> Copy() const { return writing_; }

 private:
  absl::flat_hash_map<int, int> late_;
  absl::flat_hash_set<int> writing_;
  std::vector<int> parts_;
};
)"},
                    NamedInput<std::string_view>{"AnElementThatPointsAtIt", R"(
struct File {
  int fd;
  std::string name;
};

template <typename T>
class Held {
 public:
  T *get() const { return value_.get(); }

 private:
  std::shared_ptr<T> value_;
};
class Table {
 public:
  Held<File> FileOf(int id) { return held_[id]; }
  File *Lent(int id) { return held_[id].get(); }  // HIT
  File &Shared(int id) { return *shared_[id]; }  // HIT

 private:
  absl::flat_hash_map<int, Held<File>> held_;
  absl::flat_hash_map<int, std::shared_ptr<File>> shared_;
};
// With a count of its own.
template <typename T>
struct Box {
  T value;
  int holders;
};
template <typename T>
class Counted {
 public:
  Counted(const Counted &);
  template <typename U>
  Counted(const Counted<U> &);
  ~Counted() { delete box_; }
  T &operator*() const { return box_->value; }
  T *get() const { return &box_->value; }

 private:
  Box<T> *box_;
  int uses_;
};
// Has nothing of what it points at, whatever it does at its end.
struct Guard {
  ~Guard() { ++file->fd; }
  File *file;
};
class CountedTable {
 public:
  Counted<File> FileOf(int id) { return counted_[id]; }
  Counted<const File> ToRead(int id) { return counted_[id]; }
  std::optional<Counted<File>> IfAny(int id) { return counted_[id]; }
  Guard Guarded(int id) { return Guard{counted_[id].get()}; }  // HIT
  File *Lent(int id) { return counted_[id].get(); }  // HIT
  File &Shared(int id) { return *counted_[id]; }  // HIT

 private:
  absl::flat_hash_map<int, Counted<File>> counted_;
};
// What has no end of its own ends nothing.
struct Pointer {
  ~Pointer() = default;
  File *file;
};
class Others {
 public:
  File *Find(int id) { return pointers_[id].file; }

 private:
  absl::flat_hash_map<int, Pointer> pointers_;
};
class Owner {
 public:
  File *Find(int id) { return files_[id].get(); }
  std::unique_ptr<File> &Pointer(int id) { return files_[id]; }  // HIT

 private:
  absl::flat_hash_map<int, std::unique_ptr<File>> files_;
};
)"},
                    NamedInput<std::string_view>{"ACallbackThatMayPause", R"(
struct File {
  int fd;
  std::string name;
};

struct Task {
  struct promise_type {};
};
struct Awaiter {
  bool await_ready();
};
struct Operand {
  Awaiter operator co_await();
};
class Table {
 public:
  void OfATask(Task (*call)(File &)) { call(list_[0]); }  // HIT
  void OfAnAwaiter(Awaiter (*call)(File &)) { call(list_[0]); }  // HIT
  void OfAnOperand(Operand (*call)(File &)) { call(list_[0]); }  // HIT
  void Each(absl::FunctionRef<co::Co<int>(File &)> call) {  // HIT
    call(list_[0]);
  }
  void EachOf(co::Co<int> (*call)(const File *)) { call(&list_[0]); }  // HIT
  template <typename F>
  void EachBy(F call) {  // HIT
    call(list_[0]);
  }
  void All(absl::FunctionRef<co::Co<int>(const absl::flat_hash_set<int> &)> call) {  // HIT
    call(keys_);
  }
  void Plain(absl::FunctionRef<void(const File &)> call) const {
    call(list_[0]);
  }
  void ByValue(absl::FunctionRef<co::Co<int>(File)> call) { call(list_[0]); }
  void OfAnother(absl::FunctionRef<co::Co<int>(File &)> call) { call(other_); }

 private:
  std::vector<File> list_;
  absl::flat_hash_set<int> keys_;
  File other_;
};
void F(Table &table) {
  table.EachBy([](File &) -> co::Co<int> { return {}; });
}
struct Base {
  co::Co<int> operator()(const File &) const;
};
struct Inherits : Base {
  using Base::operator();
};
void H(Table &table) { table.EachBy(Inherits()); }
void G(Table &table) {
  table.EachBy([](auto &) -> co::Co<int> { return {}; });
}
)"},
                    NamedInput<std::string_view>{"WhatIsNoElement", R"(
struct File {
  int fd;
  std::string name;
};

struct Other {};
class Table {
 public:
  // They touch an element, and give something else.
  const Other &ByType(int id) { return files_[id].fd > 0 ? one_ : two_; }
  const std::pair<bool, bool> &Flags(int id) {
    return files_[id].fd > 0 ? flags_ : flags_;
  }
  std::vector<File> Several(int id) { return Listed(files_[id]); }
  std::unique_ptr<File> Owned(int id) { return Made(files_[id]); }
  std::stride<int> Numbers(int id) { return StepsOf(files_[id]); }
  std::stride<std::optional<bool>> Bools(int id) { return BoolsOf(files_[id]); }
  absl::Span<bool> Bits(int id) { return BitsOf(files_[id]); }
  absl::FunctionRef<void(int)> Call(int id) { return CallOf(files_[id]); }
  absl::flat_hash_set<double>::iterator Double(int id) {
    return files_[id].fd > 0 ? doubles_.begin() : doubles_.end();
  }
  static std::vector<File> Listed(const File &);
  static std::unique_ptr<File> Made(const File &);
  static std::stride<int> StepsOf(const File &);
  static std::stride<std::optional<bool>> BoolsOf(const File &);
  static absl::Span<bool> BitsOf(const File &);
  static absl::FunctionRef<void(int)> CallOf(const File &);
  File *Another(int id) {
    files_[id];
    for (;;) break;
    return Make();
  }
  File *ByALambda(int id) {
    files_[id];
    return [this] { return &other_; }();
  }
  void Sets(int id, bool *&flag) {
    files_[id];
    flag = nullptr;
  }
  Table &Add(int id) {
    files_[id];
    return *this;
  }
  std::optional<File> Find(int id) { return files_[id]; }
  std::vector<int> Ids() const;
  const File &other() const { return other_; }
  const File &Const() const { return const_[0]; }
  std::string_view name() {
    files_[1];
    return name_;
  }
  std::string_view Kind(int id) {
    if (files_[id].fd == 1) return "one";
    return {};
  }
  File *Fresh() { return Make(); }
  static File *Make();
  File *Given(File *file) { return file; }
  File *None(int id) {
    files_[id];
    return nullptr;
  }
  void Reads(File *const &file) { files_[1] = *file; }
  void Take(int id, File &&file, const File &copy) { files_[id] = copy; }
  int operator()(int id) { return files_[id].fd; }
  co::Co<File> Later(int id) { co_return files_[id]; }
  static Table Make(int id) {
    Table made;
    made.files_[id];
    made.first_ = &made.files_[id];
    return made;
  }
  File *Last() && { return &files_[1]; }

 protected:
  File *Protected(int id) { return &files_[id]; }

 private:
  File *Private(int id) { return &files_[id]; }
  absl::flat_hash_map<int, File> files_;
  const std::vector<File> const_;
  File other_;
  File *first_;
  Other one_;
  Other two_;
  std::pair<bool, bool> flags_;
  const absl::flat_hash_set<double> doubles_;
  std::string name_;
};
template <typename T>
class NeverMade {
 public:
  T &First() { return values_[0]; }

 private:
  std::vector<T> values_;
};
void Local() {
  struct Here {
    File &First() { return files[0]; }
    std::vector<File> files;
  };
}
)"}),
    CaseName());

}  // namespace
}  // namespace bedrock
