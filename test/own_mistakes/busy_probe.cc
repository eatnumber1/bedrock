// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Works for a second and a half: less than the two seconds that a planted probe
// may.
#include <ctime>

int main() {
  constexpr std::clock_t kWork = CLOCKS_PER_SEC + CLOCKS_PER_SEC / 2;
  while (std::clock() < kWork) {
  }
  return 0;
}
