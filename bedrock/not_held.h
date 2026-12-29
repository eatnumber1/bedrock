// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_NOT_HELD_H_
#define BEDROCK_NOT_HELD_H_

#include "absl/base/attributes.h"
#include "absl/synchronization/mutex.h"

namespace bedrock {

// clang's -Wthread-safety-negative reads `!mutex_` in an annotation through an
// operator! that answers the mutex itself, which absl::Mutex lacks (clang's
// thread safety analysis documentation, "Negative capabilities").
inline const absl::Mutex &operator!(
    const absl::Mutex &mutex ABSL_ATTRIBUTE_LIFETIME_BOUND) {
  return mutex;
}

}  // namespace bedrock

#endif  // BEDROCK_NOT_HELD_H_
