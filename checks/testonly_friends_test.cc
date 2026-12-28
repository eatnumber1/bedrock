// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/testonly_friends.h"

#include <string>
#include <utility>
#include <vector>

#include "checks/source_tree.h"
#include "checks/tree_refusal.h"
#include "gmock/gmock.h"
#include "groundrules/refusal.h"
#include "groundrules/refusal_testonly.h"
#include "gtest/gtest.h"

namespace groundrules {
namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::StartsWith;

std::vector<std::string> Texts(std::vector<TreeRefusal> found) {
  std::vector<Refusal> refusals;
  refusals.reserve(found.size());
  for (TreeRefusal &refusal : found) {
    refusals.push_back(std::move(refusal.refusal));
  }
  return TextsOfRealRules(refusals);
}

TEST(NoTestonlyFriends, RefusesATemplateOrAFunctionOfATest) {
  SourceTree tree({
      {"dcfs/testonly/p.h", R"src(
#include <string>
namespace groundrules {
template <typename T>
class Rec : public Base<T> {};
int Peek(int value);
absl::Status Poke(int value) {
  int Local(int);
  return {};
}
class Plain;
}  // namespace groundrules
)src"},
      {"bench/test/t.h", R"src(MACRO_THAT_OPENS_A_BRACE }
void Time();
template <>
struct ::std::hash<int> {};
template <class T> class [[nodiscard]] Timer {};
)src"},
      {"test/qemu/s.h", R"src(namespace groundrules {
template <class T, class U>
struct Spawner {};
void Launch();
})src"},
      {"dcfs/g.h", R"src(class G {
  template <typename T>
  friend class Rec;
  friend int Peek(int value);
  friend absl::Status ::dcfs::Poke(int value);
  template <class T, class U> friend struct testing::Spawner;
  friend void Launch();
  friend class Plain;
  friend void Local(int);
  friend void Time();
  template <class T> friend class Timer;
  // template <class T> friend class Rec;
};
)src"},
      {"dcfs/g_test.cc", "class H { friend int Peek(int value); };\n"},
  });
  EXPECT_THAT(
      Texts(NoTestonlyFriends(tree)),
      ElementsAre(StartsWith("dcfs/g.h:3: "), StartsWith("dcfs/g.h:6: "),
                  StartsWith("dcfs/g.h:11: "), StartsWith("dcfs/g.h:4: "),
                  StartsWith("dcfs/g.h:5: "), StartsWith("dcfs/g.h:7: "),
                  StartsWith("dcfs/g.h:10: ")));
}

TEST(NoTestonlyFriends, AForwardDeclarationExemptsNoFriend) {
  SourceTree tree({
      {"dcfs/testonly/p.h", R"src(namespace groundrules {
template <class T>
class Rec {};
int Poke(int value) { return value; }
template <class T> void Peek(T value) {}
})src"},
      {"third_party/x/y.h", R"src(namespace groundrules {
int Poke(int value) { return value; }
template <class T> class Rec {};
})src"},
      {"dcfs/g.h", R"src(namespace groundrules {
template <class T> class Rec;
int Poke(int value);
template <class T> void Peek(T value);
class G {
  template <class T> friend class ::dcfs::Rec;
  friend int ::dcfs::Poke(int value);
  friend void Peek<>(int);
  friend void Peek<int>(int);
  template <class T> class Inner;
};
})src"},
  });
  EXPECT_THAT(
      Texts(NoTestonlyFriends(tree)),
      ElementsAre(StartsWith("dcfs/g.h:6: "), StartsWith("dcfs/g.h:7: "),
                  StartsWith("dcfs/g.h:8: "), StartsWith("dcfs/g.h:9: ")));
}

TEST(NoTestonlyFriends, PassesANameThatProductionDefinesToo) {
  SourceTree tree({
      {"dcfs/testonly/p.h", R"src(namespace groundrules {
template <class T>
class Box {};
int Probe(int);
template <class T> class Rec {};
constexpr int kLimit = Limit(3);
})src"},
      {"dcfs/box.h", R"src(namespace groundrules {
template <class T>
class Box {};
int Probe(int value) { return value; }
})src"},
      {"dcfs/g.h", R"src(class G {
  template <class T>
  friend class Box;
  friend int Probe(int value);
  friend bool operator==(const G &, const G &) = default;
  template <class T> friend class Own;
  friend void Other(int);
  friend int Limit(int);
};
)src"},
  });
  EXPECT_THAT(Texts(NoTestonlyFriends(tree)), IsEmpty());
}

}  // namespace
}  // namespace groundrules
