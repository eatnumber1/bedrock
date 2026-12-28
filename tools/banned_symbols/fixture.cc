// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Known-bad input of banned_symbols_engine_test.cc: a tiny program that calls
// realpath(3) and sleep(3), which the test bans, refers to usleep(3) from data
// alone (no function's code references it), to alarm(2) both from main and from
// data, and defines nftw64 (a banned symbol that is in the binary without any
// scanned object referencing it, as if a runtime had pulled it in). Never
// shipped.
#include <unistd.h>

#include <cstdlib>

namespace {
[[gnu::used]] int (&usleep_in_data)(useconds_t) = ::usleep;
[[gnu::used]] unsigned (&alarm_in_data)(unsigned) = ::alarm;
}  // namespace

// The object defines it and nothing refers to it from another object.
// NOLINTNEXTLINE(misc-use-internal-linkage): the binary must export the name.
int PulledIn() asm("nftw64");
// NOLINTNEXTLINE(misc-use-internal-linkage): the binary must export the name.
int PulledIn() { return EXIT_SUCCESS; }

int main() {
  // NOLINTNEXTLINE(misc-include-cleaner): C++ code may not include stdlib.h.
  bool resolved = ::realpath("", nullptr) != nullptr;
  // NOLINTNEXTLINE(concurrency-mt-unsafe): the program has one thread.
  unsigned left = ::sleep(0) + ::alarm(0);
  return PulledIn() + static_cast<int>(resolved) + static_cast<int>(left);
}
