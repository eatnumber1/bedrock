// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What a property (README.md), its predicates and the `Requires` of a contract
// may say of the memory.
#ifndef BEDROCK_EQUIVALENCE_OBJECT_H_
#define BEDROCK_EQUIVALENCE_OBJECT_H_

#include <cstddef>

#include "absl/base/nullability.h"

extern "C" {
// Whether the `size` bytes at `place` are of one object that is there. It has
// no body: a proof knows it by its name, and no other program may call it.
bool bedrock_has_object(const void *absl_nullable place, size_t size);
// The same, and that each of the bytes was set: a proof that reads one that was
// not may say nothing.
bool bedrock_is_set(const void *absl_nullable place, size_t size);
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

}  // namespace bedrock

#endif  // BEDROCK_EQUIVALENCE_OBJECT_H_
