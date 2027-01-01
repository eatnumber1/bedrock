// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The texts of x86_64_counters.c where clang knows the number, which it then
// writes into the instruction: in a byte if that is enough, or else in four.

// No header has them, as nothing calls them.
void bedrock_constant_or_byte(unsigned char *value);
void bedrock_constant_and_byte(unsigned char *value);
void bedrock_constant_add_long(long *value);
unsigned char bedrock_constant_subtract_long_to_0(long *value);
void bedrock_wide_constant_add_long(long *value);
unsigned char bedrock_wide_constant_subtract_long_to_0(long *value);

void bedrock_constant_or_byte(unsigned char *value) {
  __asm__ volatile("lock orb %b1,%0"
                   : "=m"(*value)
                   : "iq"(0), "m"(*value)
                   : "memory");
}
void bedrock_constant_and_byte(unsigned char *value) {
  __asm__ volatile("lock andb %b1,%0" : "=m"(*value) : "iq"(0), "m"(*value));
}
void bedrock_constant_add_long(long *value) {
  __asm__ volatile("lock addq %1, %0"
                   : "=m"(*value)
                   : "er"(0), "m"(*value)
                   : "memory");
}
unsigned char bedrock_constant_subtract_long_to_0(long *value) {
  unsigned char is_0;
  __asm__ volatile("lock subq %2, %0"
                   : "=m"(*value), "=@cce"(is_0)
                   : "er"(0), "m"(*value)
                   : "memory");
  return is_0;
}
void bedrock_wide_constant_add_long(long *value) {
  __asm__ volatile("lock addq %1, %0"
                   : "=m"(*value)
                   : "er"(0x1000), "m"(*value)
                   : "memory");
}
unsigned char bedrock_wide_constant_subtract_long_to_0(long *value) {
  unsigned char is_0;
  __asm__ volatile("lock subq %2, %0"
                   : "=m"(*value), "=@cce"(is_0)
                   : "er"(0x1000), "m"(*value)
                   : "memory");
  return is_0;
}
