// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// A file for a kernel. It compiles once BEFORE is changed to AFTER.
#include <linux/build_bug.h>

#define AFTER 'A'
int dcfs_of_ours(void);
int dcfs_of_ours(void) {
  static_assert(BEFORE == 'A');
  return 0;
}
