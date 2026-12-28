// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What samples.txt says of the older version. A parameter has the name of what
// it is given.
#include <stddef.h>

int not_empty(unsigned size);
int not_empty(unsigned size) { return size > 0; }

int in_the_data(unsigned found);
int in_the_data(unsigned found) { return found < 4; }

int at_most_four(unsigned found);
int at_most_four(unsigned found) { return found <= 4; }

int at_most_two(unsigned found);
int at_most_two(unsigned found) { return found <= 2; }

// Of `sorts`, `sorts_ends` and `counts`: how many of the first `most` codes
// have one of the lengths `least` to `last`. The length of a code is what
// `bits` has of it.
static unsigned short with_length(const unsigned short *lens, unsigned bits,
                                  unsigned least, unsigned last,
                                  unsigned most) {
  unsigned short found = 0;
  for (unsigned length = least; length <= last; length++) {
    for (unsigned sym = 0; sym < most; sym++) {
      found = (unsigned short)(found + ((lens[sym] & bits) == length));
    }
  }
  return found;
}

static int counted(const unsigned short *lens, unsigned bits,
                   const unsigned short *count, unsigned sym) {
  int holds = 1;
  for (unsigned length = 0; length <= 3; length++) {
    holds &= count[length] == with_length(lens, bits, length, length, sym);
  }
  return holds;
}

static int sorted(const unsigned short *lens, unsigned bits,
                  const unsigned short *offs, unsigned sym) {
  int holds = 1;
  for (unsigned length = 1; length <= 3; length++) {
    unsigned short place =
        (unsigned short)(with_length(lens, bits, 1, length - 1, 9) +
                         with_length(lens, bits, length, length, sym));
    holds &= offs[length] == place;
  }
  return holds;
}

static const unsigned kAll = 65535;
static const unsigned kEnd = 3;

int apart_from_work(const unsigned short *lens, const unsigned short *work);
int apart_from_work(const unsigned short *lens, const unsigned short *work) {
  size_t after = (size_t)((const char *)work - (const char *)lens);
  return (after >= 28) & (0 - after >= 28);
}

int lengths(const unsigned short *lens, const unsigned short *work);
int lengths(const unsigned short *lens, const unsigned short *work) {
  int holds = apart_from_work(lens, work);
  for (unsigned sym = 0; sym < 9; sym++) holds &= lens[sym] <= 3;
  return holds;
}

int counting(const unsigned short *lens, const unsigned short *count,
             unsigned sym);
int counting(const unsigned short *lens, const unsigned short *count,
             unsigned sym) {
  return counted(lens, kAll, count, sym);
}

int counting_ends(const unsigned short *lens, const unsigned short *count,
                  unsigned sym);
int counting_ends(const unsigned short *lens, const unsigned short *count,
                  unsigned sym) {
  return counted(lens, kEnd, count, sym);
}

int sorting(const unsigned short *lens, const unsigned short *offs,
            unsigned sym);
int sorting(const unsigned short *lens, const unsigned short *offs,
            unsigned sym) {
  return sorted(lens, kAll, offs, sym);
}

int sorting_ends(const unsigned short *lens, const unsigned short *offs,
                 unsigned sym);
int sorting_ends(const unsigned short *lens, const unsigned short *offs,
                 unsigned sym) {
  return sorted(lens, kEnd, offs, sym);
}

int placed(const unsigned short *lens, const unsigned short *offs,
           unsigned sym);
int placed(const unsigned short *lens, const unsigned short *offs,
           unsigned sym) {
  if (sym >= 9 || lens[sym] == 0 || lens[sym] > 3) return 1;
  return offs[lens[sym]] < 9;
}

int placed_ends(const unsigned short *lens, const unsigned short *offs,
                unsigned sym);
int placed_ends(const unsigned short *lens, const unsigned short *offs,
                unsigned sym) {
  if (sym >= 9 || (lens[sym] & kEnd) == 0) return 1;
  return offs[lens[sym] & kEnd] < 9;
}
