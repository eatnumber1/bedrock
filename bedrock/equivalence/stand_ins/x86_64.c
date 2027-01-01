// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Texts in assembly for x86-64, and C that does the same (../stand_ins.h). The
// texts are as Linux writes them, with its spaces and with what it says that
// they change.
//
// A bit number in a register may be of another word than the one that the text
// is given, before it or after it. As a constant it is less than 32, so then it
// is of this one. source: AMD64 Architecture Programmer's Manual, volume 3,
// "BT".

// No header has them, as nothing calls them in C.
unsigned char bedrock_assembly_test_bit(const unsigned long *words, long bit);
unsigned char bedrock_stand_in_test_bit(const unsigned long *words, long bit);
// Linux's set_bit() and clear_bit(), and those that are not one step for
// others, which begin with two underscores there.
void bedrock_assembly_set_bit(unsigned long *words, long bit);
void bedrock_stand_in_set_bit(unsigned long *words, long bit);
void bedrock_assembly_clear_bit(unsigned long *words, long bit);
void bedrock_stand_in_clear_bit(unsigned long *words, long bit);
void bedrock_assembly_set_bit_alone(unsigned long *words, long bit);
void bedrock_stand_in_set_bit_alone(unsigned long *words, long bit);
void bedrock_assembly_clear_bit_alone(unsigned long *words, long bit);
void bedrock_stand_in_clear_bit_alone(unsigned long *words, long bit);
// Linux's test_and_set_bit() and test_and_clear_bit(). `same` is `words`, which
// their texts also read.
unsigned char bedrock_assembly_test_and_set_bit(unsigned long *words, long bit,
                                                const unsigned long *same);
unsigned char bedrock_stand_in_test_and_set_bit(unsigned long *words, long bit,
                                                const unsigned long *same);
unsigned char bedrock_assembly_test_and_clear_bit(unsigned long *words,
                                                  long bit,
                                                  const unsigned long *same);
unsigned char bedrock_stand_in_test_and_clear_bit(unsigned long *words,
                                                  long bit,
                                                  const unsigned long *same);

enum { kBitsLog2 = 6, kBitMask = 63 };  // of the bits of a word

unsigned char bedrock_assembly_test_bit(const unsigned long *words, long bit) {
  unsigned char is_set;
  __asm__ volatile(" btq  %2,%1"
                   : "=@ccc"(is_set)
                   : "m"(*words), "Ir"(bit)
                   : "memory");
  return is_set;
}
unsigned char bedrock_stand_in_test_bit(const unsigned long *words, long bit) {
  return (words[bit >> kBitsLog2] >> (bit & kBitMask)) & 1;
}

void bedrock_assembly_set_bit(unsigned long *words, long bit) {
  __asm__ volatile("lock  btsq  %1,%0" : : "m"(*words), "Ir"(bit) : "memory");
}
void bedrock_stand_in_set_bit(unsigned long *words, long bit) {
  __atomic_fetch_or(&words[bit >> kBitsLog2], 1UL << (bit & kBitMask),
                    __ATOMIC_SEQ_CST);
}

void bedrock_assembly_clear_bit(unsigned long *words, long bit) {
  __asm__ volatile("lock  btrq  %1,%0" : : "m"(*words), "Ir"(bit) : "memory");
}
void bedrock_stand_in_clear_bit(unsigned long *words, long bit) {
  __atomic_fetch_and(&words[bit >> kBitsLog2], ~(1UL << (bit & kBitMask)),
                     __ATOMIC_SEQ_CST);
}

void bedrock_assembly_set_bit_alone(unsigned long *words, long bit) {
  __asm__ volatile(" btsq  %1,%0" : : "m"(*words), "Ir"(bit) : "memory");
}
void bedrock_stand_in_set_bit_alone(unsigned long *words, long bit) {
  words[bit >> kBitsLog2] |= 1UL << (bit & kBitMask);
}

void bedrock_assembly_clear_bit_alone(unsigned long *words, long bit) {
  __asm__ volatile(" btrq  %1,%0" : : "m"(*words), "Ir"(bit) : "memory");
}
void bedrock_stand_in_clear_bit_alone(unsigned long *words, long bit) {
  words[bit >> kBitsLog2] &= ~(1UL << (bit & kBitMask));
}

unsigned char bedrock_assembly_test_and_set_bit(unsigned long *words, long bit,
                                                const unsigned long *same) {
  unsigned char was_set;
  __asm__ volatile("lock  btsq  %2, %0"
                   : "=m"(*words), "=@ccc"(was_set)
                   : "Ir"(bit), "m"(*same)
                   : "memory");
  return was_set;
}
unsigned char bedrock_stand_in_test_and_set_bit(unsigned long *words, long bit,
                                                const unsigned long *same) {
  (void)same;
  unsigned long one = 1UL << (bit & kBitMask);
  return (__atomic_fetch_or(&words[bit >> kBitsLog2], one, __ATOMIC_SEQ_CST) &
          one) != 0;
}

unsigned char bedrock_assembly_test_and_clear_bit(unsigned long *words,
                                                  long bit,
                                                  const unsigned long *same) {
  unsigned char was_set;
  __asm__ volatile("lock  btrq  %2, %0"
                   : "=m"(*words), "=@ccc"(was_set)
                   : "Ir"(bit), "m"(*same)
                   : "memory");
  return was_set;
}
unsigned char bedrock_stand_in_test_and_clear_bit(unsigned long *words,
                                                  long bit,
                                                  const unsigned long *same) {
  (void)same;
  unsigned long one = 1UL << (bit & kBitMask);
  return (__atomic_fetch_and(&words[bit >> kBitsLog2], ~one, __ATOMIC_SEQ_CST) &
          one) != 0;
}
