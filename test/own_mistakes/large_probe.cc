// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Allocates more memory than a program with planted mistakes may have.
#include <cstddef>
#include <cstdlib>

int main() {
  constexpr size_t kLarge = size_t{1} << 30;
  // Volatile, so that the allocation is made.
  void *volatile large = std::malloc(kLarge);
  return large == nullptr ? 1 : 0;
}
