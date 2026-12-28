// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The friends that a class of the product's code may not have.
//
// A matcher of clang-tidy can judge a friend class. It cannot see a friend that
// is a whole class template (`template <class T> friend class R;`), nor ask in
// which file a friend function was first declared. Those are judged here, by
// name.
#ifndef GROUNDRULES_CHECKS_TESTONLY_FRIENDS_H_
#define GROUNDRULES_CHECKS_TESTONLY_FRIENDS_H_

#include <vector>

#include "checks/source_tree.h"
#include "checks/tree_refusal.h"

namespace groundrules {

// Outside third_party/, no class of the product's code has a friend that is a
// class template or a free function of a file of tests. A name that other code
// defines too is not refused. A forward declaration does not define it: a
// qualified friend only compiles after one.
std::vector<TreeRefusal> NoTestonlyFriends(const SourceTree &tree);

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_TESTONLY_FRIENDS_H_
