// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Texts in assembly for x86-64 that change a number or a byte in one step, and
// C that does the same (../stand_ins.h). The texts are as Linux writes them.
//
// Each function has the operands of its text, in their order: what is changed
// is there twice, as it is also read. Nothing else is read of `same`.

// No header has them, as nothing calls them in C.
void bedrock_assembly_or_byte(unsigned char *value, int number,
                              const unsigned char *same);
void bedrock_stand_in_or_byte(unsigned char *value, int number,
                              const unsigned char *same);
void bedrock_assembly_and_byte(unsigned char *value, int number,
                               const unsigned char *same);
void bedrock_stand_in_and_byte(unsigned char *value, int number,
                               const unsigned char *same);
void bedrock_assembly_increment(int *value, const int *same);
void bedrock_stand_in_increment(int *value, const int *same);
void bedrock_assembly_increment_long(long *value, const long *same);
void bedrock_stand_in_increment_long(long *value, const long *same);
void bedrock_assembly_decrement(int *value, const int *same);
void bedrock_stand_in_decrement(int *value, const int *same);
unsigned char bedrock_assembly_decrement_to_0(int *value, const int *same);
unsigned char bedrock_stand_in_decrement_to_0(int *value, const int *same);
void bedrock_assembly_add_long(long *value, long number, const long *same);
void bedrock_stand_in_add_long(long *value, long number, const long *same);
unsigned char bedrock_assembly_subtract_long_to_0(long *value, long number,
                                                  const long *same);
unsigned char bedrock_stand_in_subtract_long_to_0(long *value, long number,
                                                  const long *same);

void bedrock_assembly_or_byte(unsigned char *value, int number,
                              const unsigned char *same) {
  __asm__ volatile("lock orb %b1,%0"
                   : "=m"(*value)
                   : "iq"(number), "m"(*same)
                   : "memory");
}
void bedrock_stand_in_or_byte(unsigned char *value, int number,
                              const unsigned char *same) {
  (void)same;
  __atomic_fetch_or(value, (unsigned char)number, __ATOMIC_SEQ_CST);
}

void bedrock_assembly_and_byte(unsigned char *value, int number,
                               const unsigned char *same) {
  __asm__ volatile("lock andb %b1,%0"
                   : "=m"(*value)
                   : "iq"(number), "m"(*same));
}
void bedrock_stand_in_and_byte(unsigned char *value, int number,
                               const unsigned char *same) {
  (void)same;
  __atomic_fetch_and(value, (unsigned char)number, __ATOMIC_SEQ_CST);
}

void bedrock_assembly_increment(int *value, const int *same) {
  __asm__ volatile("lock incl %0" : "=m"(*value) : "m"(*same) : "memory");
}
void bedrock_stand_in_increment(int *value, const int *same) {
  (void)same;
  __atomic_fetch_add(value, 1, __ATOMIC_SEQ_CST);
}

void bedrock_assembly_increment_long(long *value, const long *same) {
  __asm__ volatile("lock incq %0" : "=m"(*value) : "m"(*same) : "memory");
}
void bedrock_stand_in_increment_long(long *value, const long *same) {
  (void)same;
  __atomic_fetch_add(value, 1, __ATOMIC_SEQ_CST);
}

void bedrock_assembly_decrement(int *value, const int *same) {
  __asm__ volatile("lock decl %0" : "=m"(*value) : "m"(*same) : "memory");
}
void bedrock_stand_in_decrement(int *value, const int *same) {
  (void)same;
  __atomic_fetch_sub(value, 1, __ATOMIC_SEQ_CST);
}

unsigned char bedrock_assembly_decrement_to_0(int *value, const int *same) {
  unsigned char is_0;
  __asm__ volatile("lock decl %0"
                   : "=m"(*value), "=@cce"(is_0)
                   : "m"(*same)
                   : "memory");
  return is_0;
}
unsigned char bedrock_stand_in_decrement_to_0(int *value, const int *same) {
  (void)same;
  return __atomic_sub_fetch(value, 1, __ATOMIC_SEQ_CST) == 0;
}

void bedrock_assembly_add_long(long *value, long number, const long *same) {
  __asm__ volatile("lock addq %1, %0"
                   : "=m"(*value)
                   : "er"(number), "m"(*same)
                   : "memory");
}
void bedrock_stand_in_add_long(long *value, long number, const long *same) {
  (void)same;
  __atomic_fetch_add(value, number, __ATOMIC_SEQ_CST);
}

unsigned char bedrock_assembly_subtract_long_to_0(long *value, long number,
                                                  const long *same) {
  unsigned char is_0;
  __asm__ volatile("lock subq %2, %0"
                   : "=m"(*value), "=@cce"(is_0)
                   : "er"(number), "m"(*same)
                   : "memory");
  return is_0;
}
unsigned char bedrock_stand_in_subtract_long_to_0(long *value, long number,
                                                  const long *same) {
  (void)same;
  return __atomic_sub_fetch(value, number, __ATOMIC_SEQ_CST) == 0;
}
