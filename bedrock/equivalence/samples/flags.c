// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What flags.txt is about: bits of one word that are set in three ways.
struct node {
  const void *name;
  unsigned long flags;
};

enum flag { kSeen = 0, kBad = 1, kMode = 2 };

static void set_flag(unsigned long *flags, enum flag flag) {
  __atomic_fetch_or(flags, 1UL << flag, __ATOMIC_SEQ_CST);
}

void see(struct node *node);
void see(struct node *node) { set_flag(&node->flags, kSeen); }

void spoil(struct node *node);
void spoil(struct node *node) { set_flag(&node->flags, kBad); }

// Loses what another thread sets in between, but for a lock.
void set_mode(struct node *node);
void set_mode(struct node *node) { node->flags |= 1UL << kMode; }

unsigned long flags_of(const struct node *node);
unsigned long flags_of(const struct node *node) { return node->flags; }
