// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What a property (README.md), its predicates and the `Requires` of a guarantee
// may say of the memory.
#ifndef BEDROCK_EQUIVALENCE_OBJECT_H_
#define BEDROCK_EQUIVALENCE_OBJECT_H_

#include <cstddef>

#include "absl/base/nullability.h"

extern "C" {
// Whether the `size` bytes at `place` are of one object that is there. It has
// no body: a proof knows it by its name, and no other program may call it.
bool bedrock_has_object(const void *absl_nullable place, size_t size);
// The same, and whether the object has no other byte. Two such objects have no
// byte in common, unless they are one. So this is not to be said of a member,
// of an element or of a base class.
bool bedrock_is_object(const void *absl_nullable place, size_t size);
// Whether `place`, which may be any number, has the right that a line `right
// NAME` of the specification is of. `name` is a string literal of it.
bool bedrock_has_right(const void *absl_nonnull name,
                       const void *absl_nullable place);
}

namespace bedrock {

// Whether an object of type T is at `place`.
template <typename T>
bool HasObject(const T *absl_nullable place) {
  return bedrock_has_object(place, sizeof(T));
}

// The same, if it is not null.
template <typename T>
bool HasObjectIfAny(const T *absl_nullable place) {
  // Not ||, which makes a way for each.
  return (static_cast<unsigned>(place == nullptr) |
          static_cast<unsigned>(HasObject(place))) != 0;
}

// Whether an object of type T is at `place` that is a part of no other.
template <typename T>
bool IsObject(const T *absl_nullable place) {
  return bedrock_is_object(place, sizeof(T));
}

// The same, if it is not null.
template <typename T>
bool IsObjectIfAny(const T *absl_nullable place) {
  return (static_cast<unsigned>(place == nullptr) |
          static_cast<unsigned>(IsObject(place))) != 0;
}

}  // namespace bedrock

#endif  // BEDROCK_EQUIVALENCE_OBJECT_H_
