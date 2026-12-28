// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What shared_name_1.cc and shared_name_2.cc rightly share.
#ifndef BEDROCK_TOOLS_TYPE_NAMES_TESTONLY_SHARED_NAME_H_
#define BEDROCK_TOOLS_TYPE_NAMES_TESTONLY_SHARED_NAME_H_

#include <cstdint>

namespace bedrock {

struct Same {
  int number = 0;
};

template <typename T>
struct Pair {
  int first = 0;
  T second = {};
};

// For an argument that is no type of a variable.
template <typename T>
struct Named {
  int number = 0;
};

// Clang does not tell what its argument is.
template <typename T>
struct OnlyDeclared;

template <typename Declared>
struct Holder;

template <typename T>
struct Holder<OnlyDeclared<T>> {
  T held = {};
};

int First();
int64_t Second();

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_TYPE_NAMES_TESTONLY_SHARED_NAME_H_
