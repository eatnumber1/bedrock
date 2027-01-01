// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Stores over an object of another type, for types_test.cc. Neither is seen by
// a load of the address of a function.
#include <new>

#include "absl/base/nullability.h"

extern "C" {

struct Old {
  void *absl_nullable data;
};

void PutsThere(Old *absl_nonnull at, const int *absl_nonnull value);
void StoresLaundered(Old *absl_nonnull at, const int *absl_nonnull value);

void PutsThere(Old *absl_nonnull at, const int *absl_nonnull value) {
  new (at) const int *(value);
}
void StoresLaundered(Old *absl_nonnull at, const int *absl_nonnull value) {
  *std::launder(reinterpret_cast<const int **>(at)) = value;
}
}
