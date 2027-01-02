// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What image.txt is about: an error that is given in place of an address.
struct node {
  const void *name;
  unsigned long flags;
};

static struct node *good(struct node *node, int error) {
  return error == 0 ? node : (struct node *)(long)error;
}

// How far the copy of this CPU is from what it is a copy of.
extern unsigned long to_this_cpu;

void count(struct node *node);
void count(struct node *node) {
  struct node *mine =
      (struct node *)((unsigned long)node + __atomic_load_n(&to_this_cpu, 0));
  mine->name = 0;
}

void mark(struct node *node, int error);
void mark(struct node *node, int error) { good(node, error)->flags = 1; }
