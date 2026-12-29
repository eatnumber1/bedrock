// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The newer version of assembly_before.c.
int next_number(int number);

int after_next(int number);
int after_next(int number) {
  int next = next_number(number);
  return next_number(next);
}
