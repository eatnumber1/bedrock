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
