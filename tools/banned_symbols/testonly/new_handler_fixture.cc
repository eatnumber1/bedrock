// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Known-bad input of new_handler_is_seen_test: a program that sets a handler of
// `new`, which no_new_handler.txt bans.
#include <cstdlib>
#include <new>

int main() {
  std::set_new_handler(nullptr);
  return EXIT_SUCCESS;
}
