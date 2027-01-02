// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What image.txt is about: an error that is given in place of an address.
struct node {
  const void *name;
  unsigned long flags;
};

static struct node *good(struct node *node, int error) {
  return error == 0 ? node : (struct node *)(long)error;
}

void mark(struct node *node, int error);
void mark(struct node *node, int error) { good(node, error)->flags = 1; }
