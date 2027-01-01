// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The texts of x86_64.c where clang knows a number, which it then writes into
// the instruction.

// No header has them, as nothing calls them.
unsigned char bedrock_constant_test_bit(const unsigned long *words);

unsigned char bedrock_constant_test_bit(const unsigned long *words) {
  unsigned char is_set;
  __asm__ volatile(" btq  %2,%1"
                   : "=@ccc"(is_set)
                   : "m"(*words), "Ir"(0L)
                   : "memory");
  return is_set;
}
