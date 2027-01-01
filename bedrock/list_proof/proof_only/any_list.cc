// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// IntrusiveList with any number of objects.
//
// What a list always is, is said of any one or two of its objects, x and y. An
// empty list is so (any_list_add.txt), and Add and Remove keep it. Take and
// TakeLast do what Remove of the first or the last does (any_list_change.txt).
// So a list has what was added and not taken, in that order. That is argued
// here, from the properties: none says it of all calls at once.
//
// Not covered: an object that is in another list.
#include <concepts>
#include <cstddef>
#include <cstdint>

#include "absl/base/nullability.h"
#include "bedrock/equivalence/object.h"
#include "bedrock/intrusive_list.h"

namespace bedrock {

// source: the size of Object.
constexpr size_t kAlignment = 32;

// NOLINTBEGIN(misc-use-internal-linkage): in an anonymous namespace, what is
// said of these would have no name for the specs.

// Aligned as it is large, so two of them are the same or have no byte in
// common.
struct alignas(kAlignment) Object {
  ListLinks<Object> links;
  // When it was added: a later one has a larger number.
  uint64_t at = 0;
};
using List = IntrusiveList<Object, &Object::links>;
struct alignas(kAlignment) Listed {
  List list;
};
// NOLINTEND(misc-use-internal-linkage)

namespace {

// The two ends, which are private. An explicit instantiation may name them.
using End = Object *absl_nullable List::*;
template <End kFirst, End kLast>
struct Ends {
  friend Object *absl_nullable FirstOf(const Listed &listed) {
    return listed.list.*kFirst;
  }
  friend Object *absl_nullable LastOf(const Listed &listed) {
    return listed.list.*kLast;
  }
};
Object *absl_nullable FirstOf(const Listed &listed);
Object *absl_nullable LastOf(const Listed &listed);
template struct Ends<&List::first_, &List::last_>;

// Both ask for all of them at once, where && and || make a way for each.
bool All(std::same_as<bool> auto... each) {
  return (static_cast<uint32_t>(each) & ...) != 0;
}
bool Any(std::same_as<bool> auto... each) {
  return (static_cast<uint32_t>(each) | ...) != 0;
}

uintptr_t AddressOf(const void *absl_nullable place) {
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): as a number.
  return reinterpret_cast<uintptr_t>(place);
}

bool IsPlace(const void *absl_nullable place) {
  return All((place != nullptr), (AddressOf(place) % sizeof(Object) == 0));
}

// Whether there can be such an object.
bool IsObject(const Listed &listed, const Object *absl_nullable object) {
  return All(IsPlace(object), (AddressOf(object) != AddressOf(&listed)));
}

bool MayBe(const Listed &listed, const Object *absl_nullable object) {
  return Any((object == nullptr), IsObject(listed, object));
}

// Whether its bool is one, as clang relies on. Read as a bool, it would be.
bool HasBool(const Object *absl_nullable object) {
  if (object == nullptr) return true;
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): as a byte.
  return *reinterpret_cast<const unsigned char *>(&object->links.in_list) <= 1;
}

bool ArePlaces(const Listed &listed, const Object &x) {
  return All(MayBe(listed, x.links.previous), MayBe(listed, x.links.next));
}

// That it is there, and those next to it.
bool AreObjects(const Object &x) {
  return All(HasObject(&x), HasObjectIfAny(x.links.previous),
             HasObjectIfAny(x.links.next));
}

// The ends are in the list, and nothing is beyond them.
bool HasEnds(const Listed &listed) {
  const Object *first = FirstOf(listed);
  const Object *last = LastOf(listed);
  if (first == nullptr) return last == nullptr;
  if (last == nullptr) return false;
  return All(first->links.in_list, (first->links.previous == nullptr),
             last->links.in_list, (last->links.next == nullptr));
}

bool IsAfter(const Object *absl_nullable previous, const Object &x,
             const Object *absl_nullable first) {
  if (previous == nullptr) return first == &x;
  return All(previous->links.in_list, (previous->links.next == &x),
             (previous->at < x.at));
}

bool IsBefore(const Object *absl_nullable next, const Object &x,
              const Object *absl_nullable last) {
  if (next == nullptr) return last == &x;
  return All(next->links.in_list, (next->links.previous == &x),
             (next->at > x.at));
}

bool IsBetweenEnds(const Listed &listed, const Object &x) {
  const Object *first = FirstOf(listed);
  const Object *last = LastOf(listed);
  if (Any(first == nullptr, last == nullptr)) return false;
  return All(first->at <= x.at, last->at >= x.at);
}

// Of any object of the list: those next to it know it, and it is between the
// ends.
bool IsLinked(const Listed &listed, const Object &x) {
  if (!x.links.in_list) return true;
  return All(IsBetweenEnds(listed, x),
             IsAfter(x.links.previous, x, FirstOf(listed)),
             IsBefore(x.links.next, x, LastOf(listed)));
}

// Of any two objects of the list: none is skipped between them.
bool AreInOrder(const Object &x, const Object &y) {
  if (!All(x.links.in_list, y.links.in_list, &x != &y)) return true;
  if (x.at >= y.at) return x.at > y.at;
  if (Any(x.links.next == nullptr, y.links.previous == nullptr)) return false;
  return All((x.links.next->at <= y.at), (y.links.previous->at >= x.at));
}

// The ends of a list, and one of its objects.
struct State {
  const Object *absl_nullable first;
  const Object *absl_nullable last;
  ListLinks<Object> x;
  uint64_t at;

  bool operator==(const State &other) const {
    return All(first == other.first, last == other.last,
               x.previous == other.x.previous, x.next == other.x.next,
               x.in_list == other.x.in_list, at == other.at);
  }
};
State StateOf(const Listed &listed, const Object &x) {
  return {.first = FirstOf(listed),
          .last = LastOf(listed),
          .x = x.links,
          .at = x.at};
}

// What the state is once Add of `object` is done.
State Added(const Listed &listed, Object &object, const Object &x) {
  State state = StateOf(listed, x);
  if (state.last == nullptr) state.first = &object;
  if (state.last == &x) state.x.next = &object;
  if (&object == &x) state.x = {.previous = LastOf(listed), .in_list = true};
  state.last = &object;
  return state;
}

// And once Remove is.
State Removed(const Listed &listed, const Object *absl_nullable object,
              const Object &x) {
  State state = StateOf(listed, x);
  if (object == nullptr || !object->links.in_list) return state;
  const ListLinks<Object> &links = object->links;
  if (links.previous == nullptr) state.first = links.next;
  if (links.next == nullptr) state.last = links.previous;
  if (links.previous == &x) state.x.next = links.next;
  if (links.next == &x) state.x.previous = links.previous;
  if (object == &x) state.x.in_list = false;
  return state;
}

}  // namespace

// The names that the specs, any_list_*.txt, have.
extern "C" {
bool AreThere(const Listed *absl_nullable listed,
              const Object *absl_nullable object,
              const Object *absl_nullable x);
bool AreThereOne(const Listed *absl_nullable listed,
                 const Object *absl_nullable object);
bool AreAllObjects(const Listed *absl_nonnull listed,
                   const Object *absl_nonnull object,
                   const Object *absl_nonnull x);
bool AreAllObjectsOfOne(const Listed *absl_nonnull listed,
                        const Object *absl_nonnull object);
bool ObjectHasBool(const Object *absl_nonnull object);
bool XHasBool(const Object *absl_nonnull x);
bool PreviousHasBool(const Object *absl_nonnull object);
bool NextHasBool(const Object *absl_nonnull object);
bool PreviousOfXHasBool(const Object *absl_nonnull x);
bool NextOfXHasBool(const Object *absl_nonnull x);
bool FirstHasBool(const Listed *absl_nonnull listed);
bool LastHasBool(const Listed *absl_nonnull listed);
bool ListHasEnds(const Listed *absl_nonnull listed);
bool ObjectIsLinked(const Listed *absl_nonnull listed,
                    const Object *absl_nonnull object);
bool XIsLinked(const Listed *absl_nonnull listed, const Object *absl_nonnull x);
bool ObjectIsAfter(const Listed *absl_nonnull listed,
                   const Object *absl_nonnull object);
bool ObjectIsBefore(const Listed *absl_nonnull listed,
                    const Object *absl_nonnull object);
bool XIsAfter(const Listed *absl_nonnull listed, const Object *absl_nonnull x);
bool XIsBefore(const Listed *absl_nonnull listed, const Object *absl_nonnull x);
bool AreXAndObjectInOrder(const Object *absl_nonnull object,
                          const Object *absl_nonnull x);
bool AreTwo(const Object *absl_nonnull object, const Object *absl_nonnull x);
bool YIsThere(const Listed *absl_nonnull listed,
              const Object *absl_nonnull object, const Object *absl_nonnull x,
              const Object *absl_nullable y);
bool AreXAndYInOrder(const Object *absl_nonnull x,
                     const Object *absl_nonnull y);
bool AreObjectAndYInOrder(const Object *absl_nonnull object,
                          const Object *absl_nonnull y);
bool AreObjectAndXInOrder(const Object *absl_nonnull object,
                          const Object *absl_nonnull x);
bool YIsAfter(const Listed *absl_nonnull listed, const Object *absl_nonnull y);
bool YHasBool(const Object *absl_nullable y);
bool YIsBetweenEnds(const Listed *absl_nonnull listed,
                    const Object *absl_nonnull y);
bool RemoveKeepsOrder(Listed *absl_nonnull listed, Object *absl_nonnull object,
                      Object *absl_nonnull x, Object *absl_nonnull y);
bool IsNew(const Listed *absl_nonnull listed,
           const Object *absl_nonnull object);
// Of the first, IsBetweenEnds.
bool AreFirstAndLast(const Listed *absl_nonnull listed);
bool XIsOther(const Object *absl_nonnull object, const Object *absl_nonnull x);
bool NextOfXIsBetweenEnds(const Listed *absl_nonnull listed,
                          const Object *absl_nonnull x);
bool AddPutsOneIn(Listed *absl_nonnull listed, Object *absl_nonnull object,
                  Object *absl_nonnull x);
bool TakeTakesTheFirst(Listed *absl_nonnull listed, Object *absl_nonnull x);
bool TakeLastTakesTheLast(Listed *absl_nonnull listed, Object *absl_nonnull x);
bool IsXThere(const Listed *absl_nullable listed,
              const Object *absl_nullable x);
bool IsXAnObject(const Listed *absl_nonnull listed,
                 const Object *absl_nonnull x);
bool AreEndsLinked(const Listed *absl_nonnull listed);
bool ANewListIsEmpty();
bool AddKeepsEnds(Listed *absl_nonnull listed, Object *absl_nonnull object);
bool AddLinksIt(Listed *absl_nonnull listed, Object *absl_nonnull object);
bool XIsBetweenEnds(const Listed *absl_nonnull listed,
                    const Object *absl_nonnull x);
bool AddKeepsPrevious(Listed *absl_nonnull listed, Object *absl_nonnull object,
                      Object *absl_nonnull x);
bool AddKeepsNext(Listed *absl_nonnull listed, Object *absl_nonnull object,
                  Object *absl_nonnull x);
bool AddKeepsBetween(Listed *absl_nonnull listed, Object *absl_nonnull object,
                     Object *absl_nonnull x);
bool AddKeepsOrder(Listed *absl_nonnull listed, Object *absl_nonnull object,
                   Object *absl_nonnull x, Object *absl_nonnull y);
bool AddPutsItBehind(Listed *absl_nonnull listed, Object *absl_nonnull object,
                     Object *absl_nonnull x);
bool RemoveTakesOne(Listed *absl_nonnull listed, Object *absl_nonnull object,
                    Object *absl_nonnull x);
bool RemoveKeepsEnds(Listed *absl_nonnull listed, Object *absl_nonnull object);
bool RemoveKeepsPrevious(Listed *absl_nonnull listed,
                         Object *absl_nonnull object, Object *absl_nonnull x);
bool RemoveKeepsNext(Listed *absl_nonnull listed, Object *absl_nonnull object,
                     Object *absl_nonnull x);
bool RemoveKeepsBetween(Listed *absl_nonnull listed,
                        Object *absl_nonnull object, Object *absl_nonnull x);
}

bool AreThere(const Listed *absl_nullable listed,
              const Object *absl_nullable object,
              const Object *absl_nullable x) {
  return IsPlace(listed) && IsObject(*listed, object) && IsObject(*listed, x) &&
         All(MayBe(*listed, FirstOf(*listed)), MayBe(*listed, LastOf(*listed)),
             ArePlaces(*listed, *object), ArePlaces(*listed, *x));
}
bool AreAllObjects(const Listed *absl_nonnull listed,
                   const Object *absl_nonnull object,
                   const Object *absl_nonnull x) {
  return All(HasObject(listed), HasObjectIfAny(FirstOf(*listed)),
             HasObjectIfAny(LastOf(*listed)), AreObjects(*object),
             AreObjects(*x));
}
bool AreAllObjectsOfOne(const Listed *absl_nonnull listed,
                        const Object *absl_nonnull object) {
  return AreAllObjects(listed, object, object);
}
bool AreThereOne(const Listed *absl_nullable listed,
                 const Object *absl_nullable object) {
  return AreThere(listed, object, object);
}
bool ObjectHasBool(const Object *absl_nonnull object) {
  return HasBool(object);
}
bool XHasBool(const Object *absl_nonnull x) { return HasBool(x); }
bool PreviousHasBool(const Object *absl_nonnull object) {
  return HasBool(object->links.previous);
}
bool NextHasBool(const Object *absl_nonnull object) {
  return HasBool(object->links.next);
}
bool PreviousOfXHasBool(const Object *absl_nonnull x) {
  return HasBool(x->links.previous);
}
bool NextOfXHasBool(const Object *absl_nonnull x) {
  return HasBool(x->links.next);
}
bool FirstHasBool(const Listed *absl_nonnull listed) {
  return HasBool(FirstOf(*listed));
}
bool LastHasBool(const Listed *absl_nonnull listed) {
  return HasBool(LastOf(*listed));
}
bool ListHasEnds(const Listed *absl_nonnull listed) { return HasEnds(*listed); }
bool ObjectIsLinked(const Listed *absl_nonnull listed,
                    const Object *absl_nonnull object) {
  return IsLinked(*listed, *object);
}
bool ObjectIsAfter(const Listed *absl_nonnull listed,
                   const Object *absl_nonnull object) {
  return IsAfter(object->links.previous, *object, FirstOf(*listed));
}
bool ObjectIsBefore(const Listed *absl_nonnull listed,
                    const Object *absl_nonnull object) {
  return IsBefore(object->links.next, *object, LastOf(*listed));
}
bool XIsAfter(const Listed *absl_nonnull listed, const Object *absl_nonnull x) {
  return IsAfter(x->links.previous, *x, FirstOf(*listed));
}
bool XIsBefore(const Listed *absl_nonnull listed,
               const Object *absl_nonnull x) {
  return IsBefore(x->links.next, *x, LastOf(*listed));
}
bool XIsLinked(const Listed *absl_nonnull listed,
               const Object *absl_nonnull x) {
  return IsLinked(*listed, *x);
}
bool AreXAndObjectInOrder(const Object *absl_nonnull object,
                          const Object *absl_nonnull x) {
  return AreInOrder(*x, *object) && AreInOrder(*object, *x);
}

// Two that are in the list.
bool AreTwo(const Object *absl_nonnull object, const Object *absl_nonnull x) {
  return All(object != x, object->links.in_list, x->links.in_list);
}

bool RemoveTakesOne(Listed *absl_nonnull listed, Object *absl_nonnull object,
                    Object *absl_nonnull x) {
  bool was_in = object->links.in_list;
  State after = Removed(*listed, object, *x);
  return listed->list.Remove(*object) == was_in &&
         StateOf(*listed, *x) == after;
}

bool RemoveKeepsEnds(Listed *absl_nonnull listed, Object *absl_nonnull object) {
  listed->list.Remove(*object);
  return HasEnds(*listed);
}

bool RemoveKeepsPrevious(Listed *absl_nonnull listed,
                         Object *absl_nonnull object, Object *absl_nonnull x) {
  listed->list.Remove(*object);
  return IsAfter(x->links.previous, *x, FirstOf(*listed));
}

bool RemoveKeepsNext(Listed *absl_nonnull listed, Object *absl_nonnull object,
                     Object *absl_nonnull x) {
  listed->list.Remove(*object);
  return IsBefore(x->links.next, *x, LastOf(*listed));
}

bool RemoveKeepsBetween(Listed *absl_nonnull listed,
                        Object *absl_nonnull object, Object *absl_nonnull x) {
  listed->list.Remove(*object);
  return IsBetweenEnds(*listed, *x);
}

bool YIsThere(const Listed *absl_nonnull listed,
              const Object *absl_nonnull object, const Object *absl_nonnull x,
              const Object *absl_nullable y) {
  return IsObject(*listed, y) &&
         All(ArePlaces(*listed, *y), y != x, y != object, y->links.in_list) &&
         AreObjects(*y);
}
bool AreXAndYInOrder(const Object *absl_nonnull x,
                     const Object *absl_nonnull y) {
  return AreInOrder(*x, *y);
}
bool AreObjectAndYInOrder(const Object *absl_nonnull object,
                          const Object *absl_nonnull y) {
  return AreInOrder(*object, *y);
}
bool AreObjectAndXInOrder(const Object *absl_nonnull object,
                          const Object *absl_nonnull x) {
  return AreInOrder(*x, *object);
}
bool YIsAfter(const Listed *absl_nonnull listed, const Object *absl_nonnull y) {
  return IsAfter(y->links.previous, *y, FirstOf(*listed));
}

bool YHasBool(const Object *absl_nullable y) {
  return IsPlace(y) && HasBool(y);
}
bool YIsBetweenEnds(const Listed *absl_nonnull listed,
                    const Object *absl_nonnull y) {
  return IsBetweenEnds(*listed, *y);
}

bool RemoveKeepsOrder(Listed *absl_nonnull listed, Object *absl_nonnull object,
                      Object *absl_nonnull x, Object *absl_nonnull y) {
  listed->list.Remove(*object);
  return AreInOrder(*x, *y);
}

// What is added is in no list, and comes after all that are in this one.
bool IsNew(const Listed *absl_nonnull listed,
           const Object *absl_nonnull object) {
  const Object *last = LastOf(*listed);
  return !object->links.in_list && (last == nullptr || last->at < object->at);
}
bool AreFirstAndLast(const Listed *absl_nonnull listed) {
  const Object *first = FirstOf(*listed);
  return first == nullptr || IsBetweenEnds(*listed, *first);
}
bool XIsOther(const Object *absl_nonnull object, const Object *absl_nonnull x) {
  return All(x != object, x->links.in_list);
}

bool NextOfXIsBetweenEnds(const Listed *absl_nonnull listed,
                          const Object *absl_nonnull x) {
  const Object *next = x->links.next;
  return next == nullptr || IsBetweenEnds(*listed, *next);
}

bool AddPutsOneIn(Listed *absl_nonnull listed, Object *absl_nonnull object,
                  Object *absl_nonnull x) {
  State after = Added(*listed, *object, *x);
  listed->list.Add(*object);
  return StateOf(*listed, *x) == after;
}

bool AddKeepsEnds(Listed *absl_nonnull listed, Object *absl_nonnull object) {
  listed->list.Add(*object);
  return HasEnds(*listed) && LastOf(*listed) == object;
}

bool AddLinksIt(Listed *absl_nonnull listed, Object *absl_nonnull object) {
  listed->list.Add(*object);
  return IsLinked(*listed, *object);
}

bool XIsBetweenEnds(const Listed *absl_nonnull listed,
                    const Object *absl_nonnull x) {
  return IsBetweenEnds(*listed, *x);
}

bool AddKeepsPrevious(Listed *absl_nonnull listed, Object *absl_nonnull object,
                      Object *absl_nonnull x) {
  listed->list.Add(*object);
  return IsAfter(x->links.previous, *x, FirstOf(*listed));
}

bool AddKeepsNext(Listed *absl_nonnull listed, Object *absl_nonnull object,
                  Object *absl_nonnull x) {
  listed->list.Add(*object);
  return IsBefore(x->links.next, *x, LastOf(*listed));
}

bool AddKeepsBetween(Listed *absl_nonnull listed, Object *absl_nonnull object,
                     Object *absl_nonnull x) {
  listed->list.Add(*object);
  return IsBetweenEnds(*listed, *x);
}

bool AddKeepsOrder(Listed *absl_nonnull listed, Object *absl_nonnull object,
                   Object *absl_nonnull x, Object *absl_nonnull y) {
  listed->list.Add(*object);
  return AreInOrder(*x, *y);
}

bool AddPutsItBehind(Listed *absl_nonnull listed, Object *absl_nonnull object,
                     Object *absl_nonnull x) {
  listed->list.Add(*object);
  return x->at < object->at && AreInOrder(*x, *object);
}

bool IsXThere(const Listed *absl_nullable listed,
              const Object *absl_nullable x) {
  return AreThere(listed, x, x);
}
bool IsXAnObject(const Listed *absl_nonnull listed,
                 const Object *absl_nonnull x) {
  return AreAllObjects(listed, x, x);
}
// Of the first and the last, IsLinked, but for what is next to them.
bool AreEndsLinked(const Listed *absl_nonnull listed) {
  const Object *first = FirstOf(*listed);
  const Object *last = LastOf(*listed);
  return first == nullptr || last == nullptr ||
         (All(ArePlaces(*listed, *first), ArePlaces(*listed, *last)) &&
          All(AreObjects(*first), AreObjects(*last)));
}

bool TakeTakesTheFirst(Listed *absl_nonnull listed, Object *absl_nonnull x) {
  const Object *first = FirstOf(*listed);
  State after = Removed(*listed, first, *x);
  return listed->list.First() == first &&
         listed->list.empty() == (first == nullptr) &&
         listed->list.Take() == first && StateOf(*listed, *x) == after;
}

bool TakeLastTakesTheLast(Listed *absl_nonnull listed, Object *absl_nonnull x) {
  const Object *last = LastOf(*listed);
  State after = Removed(*listed, last, *x);
  return listed->list.TakeLast() == last && StateOf(*listed, *x) == after;
}

// With nothing in it, a list is as it always is.
bool ANewListIsEmpty() {
  Listed listed;
  return listed.list.empty() && HasEnds(listed);
}

}  // namespace bedrock
