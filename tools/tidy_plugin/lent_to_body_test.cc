// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What bedrock-lent-to-body refuses, each line marked, and what it accepts.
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

// Stand-ins for the library's types and for a Database.
constexpr std::string_view kLibrary = R"(
  namespace std {
  template <typename C>
  struct basic_string_view {
    basic_string_view();
    basic_string_view(const C *);
    int size() const;
    const C *data;
  };
  using string_view = basic_string_view<char>;
  template <typename C>
  struct basic_string {
    basic_string &operator=(string_view);
    operator string_view() const;
    C *data;
  };
  using string = basic_string<char>;
  template <typename T>
  struct allocator {};
  template <typename T, typename A = allocator<T>>
  struct vector {
    A policy;
    void push_back(const T &);
    int size() const;
    T *data;
  };
  template <typename T>
  struct optional {
    void emplace(const T &);
    T value;
  };
  template <typename T>
  struct default_delete {};
  template <typename T, typename D = default_delete<T>>
  struct unique_ptr {
    T *operator->() const;
    T *pointer;
  };
  template <typename F>
  struct function {
    template <typename G>
    function(G);
    void operator()() const;
    void *bound;
  };
  template <typename T, unsigned kSize>
  struct array {
    T held[kSize];
  };
  template <typename... Ts>
  struct tuple {
    void *held;
  };
  template <typename T>
  struct atomic {
    void store(T);
    T value;
  };
  enum class byte : unsigned char {};
  struct any {
    template <typename T>
    any &operator=(const T &);
    void *held;
  };
  struct mutex {
    void lock();
  };
  }  // namespace std
  class [[clang::annotate("bedrock::lent")]] Statement {
   public:
    int Step();
    std::string_view Text();
  };
  class [[clang::annotate("bedrock::lent")]] Snapshot {
   public:
    Statement *Prepared(std::string_view) const;
  };
  class Transaction : public Snapshot {};
  class [[clang::annotate("bedrock::keeps_nothing_lent")]] Database {
   public:
    template <typename Body>
    auto Read(const Body &body
              [[clang::annotate("bedrock::lends_to_body")]]) {
      return body(snapshot_);
    }
    template <typename Body>
    auto Write(const Body &body
               [[clang::annotate("bedrock::lends_to_body")]]) {
      return body(transaction_);
    }

   private:
    struct State;
    State *state_;
    const Snapshot snapshot_;
    Transaction transaction_;
  };
)";

using LentToBodyTest = testing::TestWithParam<NamedInput<std::string_view>>;

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(LentToBodyTest, FindsJustTheMarkedLines) {
  EXPECT_THAT(UnlikeMarks("bedrock-lent-to-body", kLibrary, GetParam().input),
              IsOkAndHolds(IsEmpty()));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Cases, LentToBodyTest,
    testing::Values(NamedInput<std::string_view>{"WhatOwnsItsValue", R"(
struct Row {
  std::string name;
  std::optional<int> size;
};
void F(Database &db, std::string_view sql) {
  std::string text;
  std::vector<Row> rows;
  int steps = 0;
  std::mutex mutex;
  db.Read([&](const Snapshot &s) {
    mutex.lock();
    text = s.Prepared(sql)->Text();
    rows.push_back(Row());
    return steps += s.Prepared(sql)->Step();
  });
}
struct Counted : Row {
  const std::string_view kind;
  int *count;
  Row *first;
};
void Change(Counted &);
void Change(std::array<int, 2> &);
void Log(const char *, ...);
void G(Database &db, int size, void (*pointer)(), std::unique_ptr<int> owned,
       const void *key) {
  Counted counted;
  std::array<int, 2> sizes;
  int lengths[size];
  db.Read([&](const Snapshot &) {
    Change(counted);
    Change(sizes);
    lengths[0] = 0;
    pointer();
    Log("", size);
    return owned.pointer == key;
  });
}
)"},
                    NamedInput<std::string_view>{"WhatHoldsAStatementOrAText",
                                                 R"(
struct Row {
  int size;
  std::string_view name;
};
void Put(std::vector<Row> &);
void F(Database &db) {
  Statement *statement = nullptr;
  std::string_view text;
  const Snapshot *snapshot = nullptr;
  std::vector<Row> rows;
  std::optional<Statement *> maybe;
  const char *name = nullptr;
  std::string_view *place = &text;
  db.Write([&statement](Transaction &t) {  // HIT
    statement = t.Prepared("");
  });
  db.Read([&text](const Snapshot &s) {  // HIT
    text = s.Prepared("")->Text();
  });
  db.Read([&snapshot](const Snapshot &s) {  // HIT
    snapshot = &s;
  });
  db.Read([&rows](const Snapshot &s) {  // HIT
    Put(rows);
  });
  db.Read([&maybe](const Snapshot &s) {  // HIT
    maybe.emplace(s.Prepared(""));
  });
  db.Read([&name](const Snapshot &s) {  // HIT
    name = s.Prepared("")->Text().data;
  });
  db.Read([place](const Snapshot &s) {  // HIT
    *place = s.Prepared("")->Text();
  });
  db.Read([&last = text](const Snapshot &s) {  // HIT
    last = s.Prepared("")->Text();
  });
}
struct Named : Row {};
struct Lazy {
  int Size() const;
  mutable std::string_view text;
};
struct Within {
  std::string_view &text;
};
void Change(Named &);
void Change(std::tuple<int, const char *> &);
void G(Database &db, const Lazy &lazy, const Within &within,
       std::unique_ptr<std::optional<std::string_view>> owned) {
  Transaction *transaction = nullptr;
  std::string_view texts[2];
  _Atomic(const char *) atomic;
  std::atomic<const char *> name;
  const std::byte *bytes = nullptr;
  Named named;
  std::tuple<int, const char *> both;
  db.Write([&transaction](Transaction &t) {  // HIT
    transaction = &t;
  });
  db.Read([&texts](const Snapshot &s) {  // HIT
    texts[1] = s.Prepared("")->Text();
  });
  db.Read([&atomic](const Snapshot &s) {  // HIT
    atomic = s.Prepared("")->Text().data;
  });
  db.Read([&name](const Snapshot &s) {  // HIT
    name.store(s.Prepared("")->Text().data);
  });
  db.Read([&bytes](const Snapshot &s) {  // HIT
    bytes = reinterpret_cast<const std::byte *>(s.Prepared("")->Text().data);
  });
  db.Read([&named](const Snapshot &) {  // HIT
    Change(named);
  });
  db.Read([&both](const Snapshot &) {  // HIT
    Change(both);
  });
  db.Read([&owned](const Snapshot &) {  // HIT
    owned.pointer = nullptr;
  });
  db.Read([&lazy](const Snapshot &) {  // HIT
    return lazy.Size();
  });
  db.Read([&within](const Snapshot &s) {  // HIT
    within.text = s.Prepared("")->Text();
  });
  db.Read([&texts](const auto &s) {  // HIT
    texts[0] = s.Prepared("")->Text();
  });
}
)"},
                    NamedInput<std::string_view>{"WhatIsOnlyRead", R"(
struct Query {
  std::string_view sql;
};
int F(Database &db, std::string_view sql, const Query &query,
      std::vector<std::string_view> names) {
  return db.Read([&](const Snapshot &s) {
    s.Prepared(query.sql);
    return s.Prepared(sql)->Step() + names.size() + sql.size();
  });
}
)"},
                    NamedInput<std::string_view>{"WhatCannotBeLookedThrough",
                                                 R"(
struct Unknown;
struct Holder {
  std::unique_ptr<Unknown> unknown;
};
void Use(Holder &);
void Change(Unknown &);
int Look(const Unknown &);
void F(Database &db, std::function<void()> call, Unknown &unknown) {
  std::any any;
  std::vector<std::any> several;
  void *nothing = nullptr;
  Unknown *pointer = nullptr;
  Holder holder;
  db.Read([&any](const Snapshot &s) {  // HIT
    any = s.Prepared("");
  });
  db.Read([&several](const Snapshot &) {  // HIT
    several.push_back(std::any());
  });
  db.Read([&nothing](const Snapshot &s) {  // HIT
    nothing = s.Prepared("");
  });
  db.Read([&holder](const Snapshot &) {  // HIT
    Use(holder);
  });
  db.Read([&call](const Snapshot &) {  // HIT
    call();
  });
  db.Read([&unknown](const Snapshot &) {  // HIT
    Change(unknown);
  });
  db.Read([&pointer](const Snapshot &) {  // HIT
    pointer = nullptr;
  });
  db.Read([pointer](const Snapshot &) {  // HIT
    Change(*pointer);
  });
  db.Read([nothing](const Snapshot &s) {  // HIT
    *static_cast<Statement **>(nothing) = s.Prepared("");
  });
  db.Read([&unknown](const Snapshot &) { return Look(unknown); });
}
)"},
                    NamedInput<std::string_view>{"InALambdaWithin", R"(
template <typename F>
void Run(const F &f) {
  f();
}
void F(Database &db, std::string_view sql) {
  std::string_view text;
  int steps = 0;
  auto keeps = [&text](std::string_view now) {  // HIT
    text = now;
  };
  auto reads = [&] { return sql.size() + steps; };
  db.Read([&](const Snapshot &s) { keeps(s.Prepared(sql)->Text()); });
  db.Read([&](const Snapshot &) { return reads(); });
  db.Read([&](const Snapshot &s) {
    Run([&] { steps += s.Prepared(sql)->Step(); });
  });
  db.Read([&text](const Snapshot &s) {  // HIT
    Run([&] { text = s.Prepared("")->Text(); });
  });
  db.Read([&db](const Snapshot &) {
    Run([&db] { db.Write([](Transaction &) {}); });
  });
  db.Read([&text](const Snapshot &s) {  // HIT
    Run([&last = text, &s] { last = s.Prepared("")->Text(); });
  });
  auto remembers = [text](std::string_view now) mutable {  // HIT
    text = now;
  };
  db.Read([&](const Snapshot &s) { remembers(s.Prepared("")->Text()); });
  auto counts = [&steps](const Snapshot &) { return ++steps; };
  db.Read(counts);
  db.Read(counts);
}
)"},
                    NamedInput<std::string_view>{"InTheObjectOfAMethod", R"(
struct Unknown;
class Cache;
void Pass(Cache &);
class Cache {
 public:
  void Counts() {
    db_.Read([this](const Snapshot &s) { count_ += s.Prepared(sql_)->Step(); });
  }
  void Keeps() {
    db_.Read([this](const Snapshot &s) {  // HIT
      sql_ = s.Prepared("")->Text();
      sql_ = s.Prepared(sql_)->Text();
    });
  }
  void Calls() {
    db_.Read([this](const Snapshot &s) {  // HIT
      Set(s);
    });
  }
  void Asks() const {
    other_->Read([this](const Snapshot &) { return Size(); });
  }
  void Within() {
    db_.Read([this](const Snapshot &) {
      auto count = [this] { count_ += this->Static(); };
      count();
    });
    db_.Read([this](const Snapshot &) {  // HIT
      Pass(*this);
    });
  }

 private:
  void Set(const Snapshot &);
  int Size() const;
  static int Static();
  Database db_;
  Database *other_;
  int count_ = 0;
  std::string_view sql_;
};
)"},
                    NamedInput<std::string_view>{"WhatTheBodyReturns", R"(
struct Row {
  std::string_view name;
};
Statement *Leaks(const Snapshot &s) { return s.Prepared(""); }
const Snapshot &Itself(const Snapshot &s) { return s; }
struct Reader {
  const Snapshot &snapshot;
};
int Counts(const Snapshot &s) { return s.Prepared("")->Step(); }
void F(Database &db) {
  db.Read(Counts);
  db.Read(Leaks);  // HIT
  db.Read(Itself);  // HIT
  db.Read([](const Snapshot &s) { return Reader{s}; });  // HIT
  db.Read([](const Snapshot &s) {  // HIT
    return [&s] { return s.Prepared(""); };
  });
  db.Read([](const Snapshot &s) {  // HIT
    return Row{s.Prepared("")->Text()};
  });
  db.Read([](const Snapshot &s) { return std::string(); });
  db.Read([](const auto &s) { return s.Prepared(""); });  // HIT
  db.Read([](const auto &s) { return s.Prepared("")->Step(); });
}
)"},
                    NamedInput<std::string_view>{"ABodyOfAnotherForm", R"(
struct Body {
  void operator()(const Snapshot &) const;
};
struct Runs {
  template <typename B>
  void operator()(int,
                  const B &body [[clang::annotate("bedrock::lends_to_body")]]);
};
template <typename B>
void operator+(Runs, const B &body [[clang::annotate("bedrock::lends_to_body")]]);
template <typename B>
void Passes(Database &db, const B &body) {
  db.Read(body);
}
template <typename B>
void Lends(Database &db,
           const B &body [[clang::annotate("bedrock::lends_to_body")]]) {
  db.Read(body);
}
void F(Database &db, void (*pointer)(const Snapshot &)) {
  std::string_view text;
  auto named = [&text](const Snapshot &s) {  // HIT
    text = s.Prepared("")->Text();
  };
  db.Read(named);
  auto passed = [&text](const Snapshot &s) {  // HIT
    text = s.Prepared("")->Text();
  };
  Passes(db, passed);
  db.Read(Body());  // HIT
  db.Read(pointer);  // HIT
  Lends(db, Body());  // HIT
  Runs()(1, Body());  // HIT
  Runs() + Body();  // HIT
}
)"}),
    CaseName());

}  // namespace
}  // namespace bedrock
