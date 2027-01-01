// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The texts of x86_64.c where clang knows a number, which it then writes into
// the instruction.

// No header has them, as nothing calls them.
unsigned char bedrock_constant_test_bit(const unsigned long *words);
void bedrock_constant_set_bit(unsigned long *words);
void bedrock_constant_clear_bit(unsigned long *words);
void bedrock_constant_set_bit_alone(unsigned long *words);
void bedrock_constant_clear_bit_alone(unsigned long *words);
unsigned char bedrock_constant_test_and_set_bit(unsigned long *words);
unsigned char bedrock_constant_test_and_clear_bit(unsigned long *words);

unsigned char bedrock_constant_test_bit(const unsigned long *words) {
  unsigned char is_set;
  __asm__ volatile(" btq  %2,%1"
                   : "=@ccc"(is_set)
                   : "m"(*words), "Ir"(0L)
                   : "memory");
  return is_set;
}
void bedrock_constant_set_bit(unsigned long *words) {
  __asm__ volatile("lock  btsq  %1,%0" : : "m"(*words), "Ir"(0L) : "memory");
}
void bedrock_constant_clear_bit(unsigned long *words) {
  __asm__ volatile("lock  btrq  %1,%0" : : "m"(*words), "Ir"(0L) : "memory");
}
void bedrock_constant_set_bit_alone(unsigned long *words) {
  __asm__ volatile(" btsq  %1,%0" : : "m"(*words), "Ir"(0L) : "memory");
}
void bedrock_constant_clear_bit_alone(unsigned long *words) {
  __asm__ volatile(" btrq  %1,%0" : : "m"(*words), "Ir"(0L) : "memory");
}
unsigned char bedrock_constant_test_and_set_bit(unsigned long *words) {
  unsigned char was_set;
  __asm__ volatile("lock  btsq  %2, %0"
                   : "=m"(*words), "=@ccc"(was_set)
                   : "Ir"(0L), "m"(*words)
                   : "memory");
  return was_set;
}
unsigned char bedrock_constant_test_and_clear_bit(unsigned long *words) {
  unsigned char was_set;
  __asm__ volatile("lock  btrq  %2, %0"
                   : "=m"(*words), "=@ccc"(was_set)
                   : "Ir"(0L), "m"(*words)
                   : "memory");
  return was_set;
}
