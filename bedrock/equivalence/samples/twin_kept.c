// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Linked with twin_lost.c, in which another struct has the same members.
struct kept {
  int kind;
  int size;
};

int kind_of_kept(const struct kept *kept);
int kind_of_kept(const struct kept *kept) { return kept->kind; }
