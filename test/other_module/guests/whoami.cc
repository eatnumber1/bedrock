// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Prints the user it runs as.
#include "absl/strings/str_format.h"
#include "bedrock/syscalls.h"

int main() {
  absl::PrintF("uid %d\n", bedrock::syscalls::geteuid());
  return 0;
}
