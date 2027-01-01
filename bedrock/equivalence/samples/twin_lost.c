// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Linked with twin_kept.c, in which another struct has the same members.
struct lost {
  int count;
  int left;
};

void set_lost(struct lost *lost, int count);
void set_lost(struct lost *lost, int count) { lost->count = count; }
