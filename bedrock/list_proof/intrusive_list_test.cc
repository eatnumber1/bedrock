// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/intrusive_list.h"

#include <array>
#include <cstddef>
#include <cstdint>

#include "absl/base/nullability.h"
#include "bedrock/proof/proved_test.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

constexpr uint32_t kObjects = 3;

struct Object {
  ListLinks<Object> links;
};
using List = IntrusiveList<Object, &Object::links>;

// The objects that should be in the list, in its order. Those from `size` on
// are null.
struct Expected {
  // One more than there are, for the end of the test.
  std::array<Object *absl_nullable, kObjects + 1> objects = {};
  size_t size = 0;

  void Add(Object &object) { objects.at(size++) = &object; }
  Object *absl_nullable Newest() const {
    return size > 0 ? objects.at(size - 1) : nullptr;
  }
  void Remove(const Object &object) {
    Expected kept;
    for (size_t i = 0; i < size; ++i) {
      if (objects.at(i) != &object) kept.Add(*objects.at(i));
    }
    *this = kept;
  }
};

// Whether the links of `expected` are those of a list with these alone.
bool Linked(const Expected &expected) {
  bool linked = true;
  for (size_t i = 0; i < expected.size; ++i) {
    const ListLinks<Object> &links = expected.objects.at(i)->links;
    const Object *previous = i > 0 ? expected.objects.at(i - 1) : nullptr;
    const Object *next =
        i + 1 < expected.size ? expected.objects.at(i + 1) : nullptr;
    linked = linked && links.previous == previous && links.next == next;
  }
  return linked;
}

enum class Action : uint32_t { kAdd, kTake, kTakeLast, kRemove };
constexpr uint32_t kActions = 4;
// Which objects are in the list: a bit for each.
constexpr uint32_t kStates = 1U << kObjects;

// Takes `action`, for the object `chosen` if it is about one, with those of
// `listed` in the list. They were added in the order of their numbers, which
// means nothing else.
[[gnu::noinline]] void Step(const std::array<bool, kObjects> &listed,
                            Action action, size_t chosen) {
  std::array<Object, kObjects> objects;
  List list;
  Expected expected;
  for (size_t i = 0; i < kObjects; ++i) {
    // Links that an earlier list left.
    objects.at(i).links = {.previous = &objects.front(),
                           .next = &objects.back()};
    if (listed.at(i)) {
      list.Add(objects.at(i));
      expected.Add(objects.at(i));
    }
  }

  Object &object = objects.at(chosen);
  if (action == Action::kAdd) {
    list.Add(object);
    expected.Add(object);
    SOMETIMES(expected.size == 3);
  } else if (action == Action::kTake) {
    Object *first = list.First();
    Object *taken = list.Take();
    EXPECT_TRUE(first == taken);
    EXPECT_TRUE(taken == expected.objects.front());
    if (taken != nullptr) expected.Remove(*taken);
    SOMETIMES(taken == nullptr);
  } else if (action == Action::kTakeLast) {
    Object *taken = list.TakeLast();
    EXPECT_TRUE(taken == expected.Newest());
    if (taken != nullptr) expected.Remove(*taken);
  } else if (action == Action::kRemove) {
    EXPECT_EQ(list.Remove(object), listed.at(chosen));
    expected.Remove(object);
    SOMETIMES(chosen == 1 && expected.size == 2);
  }

  EXPECT_TRUE(Linked(expected));
  size_t marked = 0;
  for (const Object &each : objects) marked += each.links.in_list ? 1 : 0;
  EXPECT_EQ(marked, expected.size);

  // Both ends are right too: one more goes behind the last, and the first is
  // the one that comes out.
  Object one_more;
  list.Add(one_more);
  Expected longer = expected;
  longer.Add(one_more);
  EXPECT_TRUE(Linked(longer));
  EXPECT_TRUE(list.Take() == longer.objects.front());
}

// a == b, which the compiler does not learn from: it would put the unknown one
// for the known one in what depends on the answer.
[[clang::optnone, gnu::noinline]] bool Same(uint32_t a, uint32_t b) {
  return a == b;
}

// A step begins and ends with the same kind of state: up to three objects, each
// in the list or not. So what holds for one step from any state holds for every
// sequence of them.
//
// Not covered: more than three objects. A call reads and writes the one that it
// is about, that one's neighbours and the ends of the list, which three have.
//
// The loops give each case values that are known, where crux would otherwise
// carry every pointer as a choice between all objects.
PROVED_TEST(IntrusiveListTest, AStepFromAnyStateLeavesTheOthersInOrder) {
  uint32_t any_state = Any32UpTo("state", kStates - 1);
  uint32_t any_action = Any32UpTo("action", kActions - 1);
  uint32_t any_chosen = Any32UpTo("chosen", kObjects - 1);
  for (uint32_t number = 0; number < kStates * kActions * kObjects; ++number) {
    uint32_t state = number / kActions / kObjects;
    uint32_t action = number / kObjects % kActions;
    uint32_t chosen = number % kObjects;
    if (!Same(state, any_state) || !Same(action, any_action) ||
        !Same(chosen, any_chosen)) {
      continue;
    }
    std::array<bool, kObjects> listed = {};
    for (uint32_t i = 0; i < kObjects; ++i) {
      listed.at(i) = (state >> i & 1) != 0;
    }
    // What is in a list is not added again.
    if (static_cast<Action>(action) == Action::kAdd && listed.at(chosen)) {
      continue;
    }
    Step(listed, static_cast<Action>(action), chosen);
  }
}

}  // namespace
}  // namespace bedrock
