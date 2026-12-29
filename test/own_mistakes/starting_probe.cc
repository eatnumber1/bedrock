// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Becomes the program that its argument names.
#include <unistd.h>

int main(int argc, char *argv[]) {
  if (argc < 2) return 2;
  execv(argv[1], argv + 1);
  return 1;
}
