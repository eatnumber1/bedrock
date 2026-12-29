// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// A program with a part in assembly (assembly.S).
int next_number(int number);

int after_next(int number);
int after_next(int number) { return next_number(next_number(number)); }
