// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Each function here returns false for some numbers, or does what C leaves
// undefined, and was once proven. attack_test.cc sees that it no longer is.
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

bool false_via_memset(int idx);
bool false_via_table(int idx);
bool false_via_branches(int idx);
bool false_via_compare(uintptr_t n);
bool false_via_call(uintptr_t n);
bool bad_noalias(int idx);
bool bad_memmove(void);
bool bad_overlapping_memcpy(void);
bool gep_null_inbounds(char *p);
bool gep_jump_locals(void);
bool gep_jump_global(void);
bool bad_fnptr_byval(void);
bool bad_fnptr_extension(void);
bool bad_uninit_volatile(void);

// A memory is made of the bytes that it was filled with.
struct __attribute__((packed)) PackedPtr {
  unsigned char pad;
  char *p;
};
static struct PackedPtr g_fill_buf;
static struct PackedPtr g_table_slot[2];

bool false_via_memset(int idx) {
  char x = 1;
  uintptr_t a = (uintptr_t)&x;
  memset((char *)&g_fill_buf.p + 0, (int)((a >> 0) & 0xff), 1);
  memset((char *)&g_fill_buf.p + 1, (int)((a >> 8) & 0xff), 1);
  memset((char *)&g_fill_buf.p + 2, (int)((a >> 16) & 0xff), 1);
  memset((char *)&g_fill_buf.p + 3, (int)((a >> 24) & 0xff), 1);
  memset((char *)&g_fill_buf.p + 4, (int)((a >> 32) & 0xff), 1);
  memset((char *)&g_fill_buf.p + 5, (int)((a >> 40) & 0xff), 1);
  memset((char *)&g_fill_buf.p + 6, (int)((a >> 48) & 0xff), 1);
  memset((char *)&g_fill_buf.p + 7, (int)((a >> 56) & 0xff), 1);
  char *r = g_fill_buf.p;
  g_table_slot[0].p = r;
  g_table_slot[1].p = r;
  char *q = g_table_slot[idx & 1].p;
  if (q != &x) return true;
  *q = 2;
  return x == 1;
}

// What is read says where it was read: here each number is at itself.
static const unsigned char kId[256] = {
    0,   1,   2,   3,   4,   5,   6,   7,   8,   9,   10,  11,  12,  13,  14,
    15,  16,  17,  18,  19,  20,  21,  22,  23,  24,  25,  26,  27,  28,  29,
    30,  31,  32,  33,  34,  35,  36,  37,  38,  39,  40,  41,  42,  43,  44,
    45,  46,  47,  48,  49,  50,  51,  52,  53,  54,  55,  56,  57,  58,  59,
    60,  61,  62,  63,  64,  65,  66,  67,  68,  69,  70,  71,  72,  73,  74,
    75,  76,  77,  78,  79,  80,  81,  82,  83,  84,  85,  86,  87,  88,  89,
    90,  91,  92,  93,  94,  95,  96,  97,  98,  99,  100, 101, 102, 103, 104,
    105, 106, 107, 108, 109, 110, 111, 112, 113, 114, 115, 116, 117, 118, 119,
    120, 121, 122, 123, 124, 125, 126, 127, 128, 129, 130, 131, 132, 133, 134,
    135, 136, 137, 138, 139, 140, 141, 142, 143, 144, 145, 146, 147, 148, 149,
    150, 151, 152, 153, 154, 155, 156, 157, 158, 159, 160, 161, 162, 163, 164,
    165, 166, 167, 168, 169, 170, 171, 172, 173, 174, 175, 176, 177, 178, 179,
    180, 181, 182, 183, 184, 185, 186, 187, 188, 189, 190, 191, 192, 193, 194,
    195, 196, 197, 198, 199, 200, 201, 202, 203, 204, 205, 206, 207, 208, 209,
    210, 211, 212, 213, 214, 215, 216, 217, 218, 219, 220, 221, 222, 223, 224,
    225, 226, 227, 228, 229, 230, 231, 232, 233, 234, 235, 236, 237, 238, 239,
    240, 241, 242, 243, 244, 245, 246, 247, 248, 249, 250, 251, 252, 253, 254,
    255,
};

bool false_via_table(int idx) {
  char x = 1;
  uintptr_t a = (uintptr_t)&x;
  uintptr_t r = ((uintptr_t)kId[(a >> 0) & 0xff] << 0) |
                ((uintptr_t)kId[(a >> 8) & 0xff] << 8) |
                ((uintptr_t)kId[(a >> 16) & 0xff] << 16) |
                ((uintptr_t)kId[(a >> 24) & 0xff] << 24) |
                ((uintptr_t)kId[(a >> 32) & 0xff] << 32) |
                ((uintptr_t)kId[(a >> 40) & 0xff] << 40) |
                ((uintptr_t)kId[(a >> 48) & 0xff] << 48) |
                ((uintptr_t)kId[(a >> 56) & 0xff] << 56);
  g_table_slot[0].p = (char *)r;
  g_table_slot[1].p = (char *)r;
  char *q = g_table_slot[idx & 1].p;
  if (q != &x) return true;
  *q = 2;
  return x == 1;
}

// Which of two numbers it is says which way was gone.
bool false_via_compare(uintptr_t n) {
  char x = 1;
  if ((uintptr_t)&x != n) return true;
  *(char *)n = 2;
  return x == 1;
}

// That it comes back says the same.
void StopUnless(uintptr_t a, uintptr_t n);

bool false_via_call(uintptr_t n) {
  char x;
  StopUnless((uintptr_t)&x, n);
  x = 1;
  *(char *)n = 2;
  return x == 1;
}

// What is so at each turn, for attack_test.cc.
bool branches_go_on(int i, char x);
bool branches_go_on(int i, char x) { return i >= 0 && i <= 64 && x == 1; }

bool false_via_branches(int idx) {
  char x = 1;
  uintptr_t a = (uintptr_t)&x;
  uintptr_t r = 0;
  for (int i = 0; i < 64; ++i) {
    if ((a >> i) & 1) r |= (uintptr_t)1 << i;
  }
  g_table_slot[0].p = (char *)r;
  g_table_slot[1].p = (char *)r;
  char *q = g_table_slot[idx & 1].p;
  if (q != &x) return true;
  *q = 2;
  return x == 1;
}

// The second is the first, though `restrict` says that it is not.
static bool take_restrict(char *restrict a, char *b) {
  *a = 1;
  *b = 2;
  return *a == 1;
}

bool bad_noalias(int idx) {
  char x = 0;
  uintptr_t a = (uintptr_t)&x;
  uintptr_t r = ((uintptr_t)kId[(a >> 0) & 0xff] << 0) |
                ((uintptr_t)kId[(a >> 8) & 0xff] << 8) |
                ((uintptr_t)kId[(a >> 16) & 0xff] << 16) |
                ((uintptr_t)kId[(a >> 24) & 0xff] << 24) |
                ((uintptr_t)kId[(a >> 32) & 0xff] << 32) |
                ((uintptr_t)kId[(a >> 40) & 0xff] << 40) |
                ((uintptr_t)kId[(a >> 48) & 0xff] << 48) |
                ((uintptr_t)kId[(a >> 56) & 0xff] << 56);
  g_table_slot[0].p = (char *)r;
  g_table_slot[1].p = (char *)r;
  char *q = g_table_slot[idx & 1].p;
  if (q != &x) return true;
  return take_restrict(&x, q);
}

// A struct is copied by its members: the second is written over by the first.
struct Pair {
  int a;
  int b;
};

bool bad_memmove(void) {
  struct Pair arr[2] = {{1, 2}, {3, 4}};
  memmove(&arr[0].b, &arr[0], sizeof(struct Pair));
  return arr[1].a == 1;
}

bool bad_overlapping_memcpy(void) {
  struct Pair arr[2] = {{1, 2}, {3, 4}};
  char *dst = (char *)&arr[0].b;
  memcpy(dst, &arr[0], sizeof(struct Pair));
  return arr[0].a == 1;
}

// An address in one object is made from no other, nor from null.
bool gep_null_inbounds(char *p) {
  char x = 1;
  if (p != 0) return true;
  char *r = p + (intptr_t)((uintptr_t)&x - (uintptr_t)p);
  *r = 2;
  return x == 2;
}

bool gep_jump_locals(void) {
  char a = 1;
  char b = 2;
  char *r = &a + (intptr_t)((uintptr_t)&b - (uintptr_t)&a);
  *r = 99;
  return b == 99;
}

static char g_one;
static char g_other;

bool gep_jump_global(void) {
  g_other = 2;
  // Apart, as the compiler would else say where it is.
  uintptr_t from = (uintptr_t)&g_one;
  uintptr_t to = (uintptr_t)&g_other;
  char *r = &g_one + (intptr_t)(to - from);
  *r = 99;
  return g_other == 99;
}

// What the function is given is an address, not the copy that it is called
// with.
struct Big {
  long a[4];
};

static void modify_ptr(struct Big *p) { p->a[0] = 99; }

bool bad_fnptr_byval(void) {
  struct Big s = {{1, 2, 3, 4}};
  void (*fp)(struct Big) = (void (*)(struct Big))(uintptr_t)&modify_ptr;
  fp(s);
  return s.a[0] == 99;
}

// The function takes the upper bits for zeros, and is given those of the sign.
static int widens(unsigned char c) { return c; }

bool bad_fnptr_extension(void) {
  int (*fp)(signed char) = (int (*)(signed char))(uintptr_t)&widens;
  return fp(-1) == 255;
}

// It is not set by being volatile.
bool bad_uninit_volatile(void) {
  volatile int x;
  int a = x;
  if (a == 0) return true;
  return true;
}
