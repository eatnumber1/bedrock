// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// A property of a function, for an array of any length.
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

unsigned largest(const unsigned *numbers, size_t count);
bool largest_is_kept(const unsigned *numbers, size_t count, size_t any);
bool largest_is_above(const unsigned *numbers, size_t count, size_t any);
bool largest_is_least(const unsigned *numbers, size_t count, size_t any);
bool fits(const unsigned *numbers, size_t count);
bool so_far(const unsigned *numbers, size_t count, size_t any, size_t i,
            unsigned most);

unsigned largest(const unsigned *numbers, size_t count) {
  unsigned most = 0;
  for (size_t i = 0; i < count; ++i) {
    if (numbers[i] > most) most = numbers[i];
  }
  return most;
}

bool largest_is_kept(const unsigned *numbers, size_t count, size_t any) {
  unsigned most = largest(numbers, count);
  return any >= count || most >= numbers[any];
}

// Wrong, if that number is the largest.
bool largest_is_above(const unsigned *numbers, size_t count, size_t any) {
  unsigned most = largest(numbers, count);
  return any >= count || most > numbers[any];
}

// Wrong, if that number is smaller than another.
bool largest_is_least(const unsigned *numbers, size_t count, size_t any) {
  unsigned most = largest(numbers, count);
  return any >= count || most <= numbers[any];
}

bool fits(const unsigned *numbers, size_t count) {
  return numbers != NULL && count <= PTRDIFF_MAX / sizeof(*numbers);
}

// At the start of each turn of the loop.
bool so_far(const unsigned *numbers, size_t count, size_t any, size_t i,
            unsigned most) {
  return fits(numbers, count) && (any >= i || most >= numbers[any]);
}
