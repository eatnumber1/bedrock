// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The newer version of each sample (before.c).
#include <stddef.h>

struct state {
  int mode;
  unsigned held;
  unsigned used;  // new
  unsigned char *out;
};

struct few {
  unsigned bits;
  unsigned others[8];
};

// What a library is given and keeps, with functions that its user has.
struct user {
  void *(*get)(void *of, unsigned count, unsigned size);
  void (*give_back)(void *of, void *memory);
  void *of;
  struct state *state;
};

struct pair {
  int first;
  unsigned char second;
};

// `value` may differ while `kind` is 7.
struct guarded {
  int kind;
  unsigned value;
  unsigned after[3];
};

// `data` is null or has at most 100 bytes.
struct window {
  unsigned char *data;
  unsigned size;
  void *(*get)(void *of, unsigned count, unsigned size);
  unsigned more[10];
};

// After what clears it, `note` may differ.
struct noted {
  int number;
  unsigned note;
  unsigned after;
};

struct group {
  struct pair pairs[3];
  int number;
};

struct code {
  unsigned char op;
  unsigned char bits;
  unsigned short value;
};

struct described {
  const unsigned *numbers;
  unsigned count;
};

static const unsigned kSquares[4] = {0, 1, 4, 9};
static const unsigned kOthers[4] = {0, 1, 4, 8};

unsigned same_sum(const unsigned char *data, size_t size);
unsigned same_sum(const unsigned char *data, size_t size) {
  unsigned total = 0;
  for (size_t at = 0; at < size; at++) {
    total = data[at] + total + (total << 1);
  }
  return total;
}

unsigned same_table(unsigned at);
unsigned same_table(unsigned at) { return at > 3 ? 0 : kSquares[at & 3]; }

void same_order_of_stores(int *a);
void same_order_of_stores(int *a) {
  a[1] = 2;
  a[0] = 1;
}

unsigned same_switch(unsigned kind, unsigned x);
unsigned same_switch(unsigned kind, unsigned x) {
  if (kind == 2) return x << 2;
  if (kind == 1) return 1 + x;
  return 0;
}

static unsigned helper(unsigned x) { return x + (x << 2); }
unsigned same_helper(unsigned x);
unsigned same_helper(unsigned x) { return 1 + helper(x); }

static unsigned only_now(unsigned x) { return 8 * x - x; }
unsigned same_inlined(unsigned x);
unsigned same_inlined(unsigned x) { return only_now(x) + 1; }

unsigned new_name(unsigned x);
unsigned new_name(unsigned x) { return x ^ 3; }
unsigned same_renamed(unsigned x);
unsigned same_renamed(unsigned x) { return new_name(x) + 1; }

void same_related(struct state *state, int is_end);
void same_related(struct state *state, int is_end) {
  state->mode = is_end ? 199 : 1;
}
int same_read_of_related(const struct state *state);
int same_read_of_related(const struct state *state) { return state->mode & 64; }

void same_new_member(struct state *state, unsigned bits);
void same_new_member(struct state *state, unsigned bits) {
  state->held = 1 + bits;
  state->used = bits;
}

void same_range(struct few *few, unsigned bits);
void same_range(struct few *few, unsigned bits) { few->bits = bits % 8; }
unsigned same_in_range(const struct few *few);
unsigned same_in_range(const struct few *few) {
  return few->bits > 8 ? 8 : few->bits;
}

unsigned same_required(const unsigned char *data, unsigned size);
unsigned same_required(const unsigned char *data, unsigned size) {
  return size == 0 ? 0 : data[0] + size;
}

unsigned same_case(unsigned kind, unsigned x);
unsigned same_case(unsigned kind, unsigned x) {
  return kind == 0 ? x : kind == 1 ? x + x : 0;
}

unsigned same_held(const unsigned char *data);
unsigned same_held(const unsigned char *data) {
  unsigned found = 0;
  for (unsigned i = 0; i < 4; i++) {
    if (data[i] == 0) found = i;
  }
  return found > 3 ? 3 : found;
}

unsigned differs_operation(unsigned a, unsigned b);
unsigned differs_operation(unsigned a, unsigned b) { return a | b; }

unsigned differs_last_turn(const unsigned char *data, size_t size);
unsigned differs_last_turn(const unsigned char *data, size_t size) {
  unsigned sum = 0;
  for (size_t i = 0; i + 1 < size; i++) sum += data[i];
  return sum;
}

unsigned differs_once(unsigned x);
unsigned differs_once(unsigned x) { return x == 123456789 ? 0 : x; }

int differs_sign(int a, int b);
int differs_sign(int a, int b) { return (unsigned)a < (unsigned)b; }

void differs_store(int *a);
void differs_store(int *a) { a[0] = 1; }

void differs_overlap(int *a, int *b);
void differs_overlap(int *a, int *b) {
  *b = 2;
  *a = 1;
}

unsigned differs_table(unsigned at);
unsigned differs_table(unsigned at) { return at < 4 ? kOthers[at] : 0; }

static unsigned other_helper(unsigned x) { return x * 5; }
unsigned differs_argument(unsigned x);
unsigned differs_argument(unsigned x) { return other_helper(x + 1) + 1; }

int differs_overflow(int a);
int differs_overflow(int a) { return a + 1; }
unsigned differs_unset(unsigned a);
unsigned differs_unset(unsigned a) {
  unsigned value;
  if (a > 3) value = a;
  return value;
}
unsigned differs_shift(unsigned a, unsigned by);
unsigned differs_shift(unsigned a, unsigned by) {
  return by <= 32 ? a << by : 0;
}

unsigned differs_end(unsigned a);
unsigned differs_end(unsigned a) {
  while (a > 9) a -= a == 100 ? 0 : 9;
  return a;
}

void differs_order_of_calls(void (*first)(int), void (*second)(int));
void differs_order_of_calls(void (*first)(int), void (*second)(int)) {
  second(2);
  first(1);
}

void differs_related(struct state *state, int is_end);
void differs_related(struct state *state, int is_end) {
  state->mode = is_end ? 198 : 1;
}

void differs_range(struct few *few, unsigned bits);
void differs_range(struct few *few, unsigned bits) { few->bits = bits; }

unsigned differs_held(const unsigned char *data);
unsigned differs_held(const unsigned char *data) {
  unsigned found = 0;
  for (unsigned i = 0; i < 4; i++) {
    if (data[i] == 0) found = i + 1;
  }
  return found > 3 ? 3 : found;
}

static unsigned with_requirement(unsigned size) { return size; }
unsigned differs_requirement(unsigned x);
unsigned differs_requirement(unsigned x) { return with_requirement(x); }

// Does the same only since no place is more than 15.
void sorts(const unsigned short *lens, unsigned short *work);
void sorts(const unsigned short *lens, unsigned short *work) {
  unsigned short count[4] = {0, 0, 0, 0};
  unsigned short offs[4];
  unsigned sym;
  for (sym = 0; sym < 9; sym++) count[lens[sym]]++;
  offs[1] = 0;
  offs[2] = count[1];
  offs[3] = (unsigned short)(offs[2] + count[2]);
  for (sym = 0; sym < 9; sym++) {
    if (lens[sym] != 0) work[offs[lens[sym]]++ & 15] = (unsigned short)sym;
  }
}

// The same of any numbers, by their last two bits.
void sorts_ends(const unsigned short *lens, unsigned short *work);
void sorts_ends(const unsigned short *lens, unsigned short *work) {
  unsigned short count[4] = {0, 0, 0, 0};
  unsigned short offs[4];
  unsigned sym;
  for (sym = 0; sym < 9; sym++) count[lens[sym] & 3]++;
  offs[1] = 0;
  offs[2] = count[1];
  offs[3] = (unsigned short)(offs[2] + count[2]);
  for (sym = 0; sym < 9; sym++) {
    if ((lens[sym] & 3) != 0)
      work[offs[lens[sym] & 3]++ & 15] = (unsigned short)sym;
  }
}

// Does the same only since the count of 1 is of the numbers that end so.
void counts(const unsigned short *lens, unsigned short *work,
            struct noted *noted);
void counts(const unsigned short *lens, unsigned short *work,
            struct noted *noted) {
  unsigned short count[4] = {0, 0, 0, 0};
  unsigned short sum;
  unsigned note;
  unsigned sym;
  for (sym = 0; sym < 14; sym++) count[lens[sym] & 3]++;
  work[0] = count[1] > 14 ? 0 : count[1];
  count[lens[0] & 3] = 1;
  sum = count[lens[1] & 3];
  sum = (unsigned short)(sum + count[lens[2] & 3]);
  sum = (unsigned short)(sum + count[lens[3] & 3]);
  sum = (unsigned short)(sum + count[lens[4] & 3]);
  sum = (unsigned short)(sum + count[lens[5] & 3]);
  work[1] = (unsigned short)((sum & 255) + (sum & 65280));
  sum = count[lens[9] & 3];
  work[4] = (unsigned short)((sum & 255) + (sum & 65280));
  ((unsigned char *)count)[lens[6] & 7] = 1;
  sum = count[lens[7] & 3];
  work[2] = (unsigned short)((sum & 255) + (sum & 65280));
  noted[0].note = 5;
  note = noted[lens[8] & 1].note;
  work[3] = (unsigned short)((note & 255) + (note & 65280));
}

int same_arithmetic(int a, int b);
int same_arithmetic(int a, int b) {
  if (b < 1 || b > 100 || a < -100 || a > 100) return 0;
  return (a >> 2) + a / b - (a ^ b) + 3 * (a % b);
}

// Both may overflow, for the same numbers.
int same_overflow(int a, int b);
int same_overflow(int a, int b) { return a * 5 - (b - a) + 0; }

long same_distance(const unsigned short *from, const unsigned short *to);
long same_distance(const unsigned short *from, const unsigned short *to) {
  long distance = to - from;
  return distance;
}

unsigned same_remainder(unsigned a);
unsigned same_remainder(unsigned a) { return a / 10 + a % 10; }

int same_text(unsigned at);
int same_text(unsigned at) {
  static const char kText[] = "a\"b\n";
  return at > 4 ? 0 : kText[at];
}

static const struct described kDescribed[2] = {{kSquares, 4}, {0, 7}};
unsigned same_described(void);
unsigned same_described(void) { return kDescribed[1].count + kSquares[2]; }
const struct described *same_address_of_described(void);
const struct described *same_address_of_described(void) {
  return &kDescribed[1];
}

void same_clear(char *to, size_t size);
void same_clear(char *to, size_t size) {
  size_t all = size;
  __builtin_memset(to, 0, all);
}

void same_copy(char *to, const char *from, size_t size);
void same_copy(char *to, const char *from, size_t size) {
  if (size == 0) {
    __builtin_memcpy(to, from, 0);
  } else {
    __builtin_memcpy(to, from, size);
  }
  *to = 1;
}

static const char kLetters[5] = {1, 2, 3, 4, 5};
void same_copy_of_table(char *to);
void same_copy_of_table(char *to) {
  __builtin_memcpy(to, kLetters, sizeof(kLetters));
}

void same_copy_of_variable(unsigned short *to, unsigned short a);
void same_copy_of_variable(unsigned short *to, unsigned short a) {
  unsigned short made[4];
  __builtin_memset(made, 0, sizeof(made));
  made[1] = (unsigned short)(a & 0xffff);
  __builtin_memcpy(to, made, sizeof(made));
}

void same_copy_of_struct(struct pair *to, const struct pair *from);
void same_copy_of_struct(struct pair *to, const struct pair *from) {
  __builtin_memcpy(to, from, sizeof(*to));
}
void same_struct_of_variable(struct pair *to, int number);
void same_struct_of_variable(struct pair *to, int number) {
  struct pair made;
  made.second = 2;
  made.first = number;
  *to = made;
}
void same_copy_of_related(struct state *to, const struct state *from);
void same_copy_of_related(struct state *to, const struct state *from) {
  if (to->held == from->held) return;
  *to = *from;
}

void same_clear_of_struct(struct state *state);
void same_clear_of_struct(struct state *state) {
  if (state->mode == 0) return;
  __builtin_memset(state, 0, sizeof(struct state));
}
void same_clear_of_group(struct group *group);
void same_clear_of_group(struct group *group) {
  __builtin_memset(group, 0, sizeof(struct group));
}
unsigned same_use_of_group(const struct group *group, unsigned at);
unsigned same_use_of_group(const struct group *group, unsigned at) {
  return at > 2 ? 9 : group->pairs[at].second;
}

// What the allocator gives is zero.
int same_allocation(struct user *user);
int same_allocation(struct user *user) {
  struct state *state =
      (struct state *)user->get(user->of, 1, sizeof(struct state));
  if (state == 0) return -4;
  __builtin_memset(state, 0, sizeof(struct state));
  user->state = state;
  state->held = 5;
  return 0;
}
void same_release(struct user *user);
void same_release(struct user *user) {
  struct state *state = user->state;
  user->give_back(user->of, state);
  user->state = 0;
}

void same_window(struct window *window);
void same_window(struct window *window) {
  window->data = (unsigned char *)window->get(0, 1, 60 + 40);
}
void same_no_window(struct window *window);
void same_no_window(struct window *window) { window->data = 0; }
unsigned same_use_of_window(const struct window *window, unsigned at);
unsigned same_use_of_window(const struct window *window, unsigned at) {
  return at > 100 ? 0 : window->data[at];
}
void same_fill_of_window(const struct window *window, unsigned size);
void same_fill_of_window(const struct window *window, unsigned size) {
  __builtin_memset(window->data, 1, size);
  if (size == 200) window->data[0] = 3;
}

unsigned same_guarded(const struct guarded *guarded);
unsigned same_guarded(const struct guarded *guarded) {
  return guarded->kind != 7 ? guarded->value : 0;
}
void same_store_of_guarded(struct guarded *guarded, unsigned value);
void same_store_of_guarded(struct guarded *guarded, unsigned value) {
  guarded->kind = 7;
  guarded->value = value + 1;
}

int same_but_note(struct noted *noted, int number);
int same_but_note(struct noted *noted, int number) {
  noted->number = number;
  noted->note = 3;
  if (number < 0) return -1;
  return 0;
}
int same_call_of_note(struct noted *noted);
int same_call_of_note(struct noted *noted) {
  return 1 + same_but_note(noted, 4);
}

static void sets(unsigned *to, unsigned value) { *to = 1 + value; }
unsigned same_shared(unsigned value);
unsigned same_shared(unsigned value) {
  unsigned result = 0;
  sets(&result, value);
  return result + result;
}

extern int kUnknown;
extern int unknown_function(int a);
int same_outside(int a);
int same_outside(int a) {
  int result = unknown_function(a);
  return result + kUnknown;
}

static int sVariable;
int same_variable(void);
int same_variable(void) { return sVariable += 1; }

const unsigned *same_address(unsigned at);
const unsigned *same_address(unsigned at) { return &kSquares[at % 2]; }

unsigned differs_guarded(const struct guarded *guarded);
unsigned differs_guarded(const struct guarded *guarded) {
  return guarded->kind == 6 ? 0 : guarded->value + (guarded->kind == 5);
}
void differs_window(struct window *window);
void differs_window(struct window *window) {
  window->data = (unsigned char *)window->get(0, 1, 101);
}
void differs_window_of_other(struct window *window, unsigned char *data);
void differs_window_of_other(struct window *window, unsigned char *data) {
  window->data = data;
}
unsigned differs_use_of_window(const struct window *window, unsigned at);
unsigned differs_use_of_window(const struct window *window, unsigned at) {
  return (at & 127) > 98 ? 0 : window->data[at & 127];
}
int differs_note(struct noted *noted, int number);
int differs_note(struct noted *noted, int number) {
  noted->number = number;
  if (number < 0) return -1;
  noted->note = 4;
  return 0;
}
void differs_copy(char *to, const char *from, size_t size);
void differs_copy(char *to, const char *from, size_t size) {
  __builtin_memcpy(to, from, size / 2 + size / 2);
}
void differs_clear(char *to, size_t size);
void differs_clear(char *to, size_t size) { __builtin_memset(to, 1, size); }
int differs_text(unsigned at);
int differs_text(unsigned at) {
  static const char kText[] = "abd";
  return at < 4 ? kText[at] : 0;
}
unsigned differs_shared(unsigned value);
unsigned differs_shared(unsigned value) {
  unsigned result = 0;
  sets(&result, value);
  return result + 1;
}
int differs_outside(int a);
int differs_outside(int a) { return unknown_function(a + 1); }
int differs_division(int a);
int differs_division(int a) { return a / -1; }

// What was read before a loop may be one of two values in it.
unsigned same_codes(const struct code *codes, unsigned at, unsigned size);
unsigned same_codes(const struct code *codes, unsigned at, unsigned size) {
  struct code here = codes[at];
  unsigned total = 0;
  for (unsigned i = 0; i < size; i++) total += here.bits + (here.op & 64);
  return total;
}
unsigned differs_codes(const struct code *codes, unsigned at, unsigned size);
unsigned differs_codes(const struct code *codes, unsigned at, unsigned size) {
  struct code here = codes[at];
  unsigned total = 0;
  for (unsigned i = 0; i < size; i++) total += (here.op & 4) + here.bits;
  return total;
}

// During the loop only one of two members is as it was.
unsigned same_late_store(struct state *state, struct state *other,
                         const unsigned char *data, size_t size);
unsigned same_late_store(struct state *state, struct state *other,
                         const unsigned char *data, size_t size) {
  (void)other;
  unsigned total = 0;
  state->held = 2;
  for (size_t i = 0; i < size; i++) total += data[i];
  total += state->held;
  return total;
}
unsigned same_lost_member(struct state *state, struct state *other,
                          const unsigned char *data, size_t size);
unsigned same_lost_member(struct state *state, struct state *other,
                          const unsigned char *data, size_t size) {
  (void)other;
  unsigned total = 0;
  state->held = 2;
  for (size_t i = 0; i < size; i++) total += data[i];
  state->held = 4;
  return total;
}

// `held` has a few values, each of which says what comes next.
void same_steps(struct state *state, unsigned size);
void same_steps(struct state *state, unsigned size) {
  state->held = 1;
  while (size > 0) {
    size -= 1;
    if (state->held == 2) {
      state->held = 3;
    } else if (state->held == 1) {
      state->held = 2;
    } else {
      state->held = 1;
    }
  }
}
// It has more here, of which nothing is kept.
void same_many_steps(struct state *state, unsigned size);
void same_many_steps(struct state *state, unsigned size) {
  state->held = 1;
  while (size > 0) {
    size--;
    unsigned held = state->held;
    state->held = held >= 1 && held <= 4 ? held + 1 : 1;
  }
}
// The member is what a variable has.
unsigned same_known_member(const struct state *state, const unsigned char *data,
                           size_t size);
unsigned same_known_member(const struct state *state, const unsigned char *data,
                           size_t size) {
  unsigned held = state->held;
  unsigned total = held;
  for (size_t i = 0; i < size; i++) total += data[i] + state->held;
  return total;
}
// One version has a place where ways meet that the other does not have.
unsigned same_fewer_ways(const unsigned char *data, size_t size, int twice);
unsigned same_fewer_ways(const unsigned char *data, size_t size, int twice) {
  unsigned total = (unsigned)(twice != 0);
  for (size_t i = 0; i < size; i++) total += data[i];
  return total;
}
unsigned same_more_ways(const unsigned char *data, size_t size, int twice);
unsigned same_more_ways(const unsigned char *data, size_t size, int twice) {
  unsigned total = 0;
  if (twice != 0) total = 1;
  for (size_t i = 0; i < size; i++) total += data[i];
  return total;
}
// Which kind of a function it calls is checked at each call.
void *same_allocation_of(const struct window *window, unsigned count);
void *same_allocation_of(const struct window *window, unsigned count) {
  return window->get((void *)0, count, 2 + 2);
}
