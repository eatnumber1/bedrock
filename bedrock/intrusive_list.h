// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_INTRUSIVE_LIST_H_
#define BEDROCK_INTRUSIVE_LIST_H_

#include "absl/base/nullability.h"

namespace bedrock {

// What a T has in it to be in an IntrusiveList. Only the list touches it.
template <typename T>
struct ListLinks {
  T *absl_nullable previous = nullptr;
  T *absl_nullable next = nullptr;
  bool in_list = false;
};

// Objects of others in the order in which they were added. The list is made of
// the member `kLinks` of each, so it allocates nothing, and an object is in one
// list at most and stays where it is meanwhile.
// bedrock/list_proof proves it, for any number of objects.
template <typename T, ListLinks<T> T::*kLinks>
class IntrusiveList {
 public:
  IntrusiveList() = default;
  IntrusiveList(const IntrusiveList &) = delete;
  IntrusiveList &operator=(const IntrusiveList &) = delete;
  IntrusiveList(IntrusiveList &&) = delete;
  IntrusiveList &operator=(IntrusiveList &&) = delete;
  ~IntrusiveList() = default;

  bool empty() const { return first_ == nullptr; }

  // `object` is in no list.
  void Add(T &object) {
    object.*kLinks = {.previous = last_, .in_list = true};
    T *absl_nullable &before =
        last_ != nullptr ? (last_->*kLinks).next : first_;
    before = &object;
    last_ = &object;
  }

  // The first, which stays. Null when the list is empty.
  T *absl_nullable First() { return first_; }

  // Takes the first out. Null when the list is empty.
  T *absl_nullable Take() {
    T *first = first_;
    if (first != nullptr) Remove(*first);
    return first;
  }

  // The same with the last.
  T *absl_nullable TakeLast() {
    T *last = last_;
    if (last != nullptr) Remove(*last);
    return last;
  }

  // Takes `object` out. False when it is in no list.
  bool Remove(T &object) {
    ListLinks<T> &links = object.*kLinks;
    if (!links.in_list) return false;
    T *absl_nullable &before =
        links.previous != nullptr ? (links.previous->*kLinks).next : first_;
    T *absl_nullable &after =
        links.next != nullptr ? (links.next->*kLinks).previous : last_;
    before = links.next;
    after = links.previous;
    links.in_list = false;
    return true;
  }

 private:
  T *absl_nullable first_ = nullptr;
  T *absl_nullable last_ = nullptr;
};

}  // namespace bedrock

#endif  // BEDROCK_INTRUSIVE_LIST_H_
