// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// A file for a kernel. It compiles once BEFORE is changed to AFTER.
#include <linux/build_bug.h>

#define AFTER 1
int dcfs_of_ours(void);
int dcfs_of_ours(void) {
  static_assert(BEFORE == 1);
  return 0;
}
