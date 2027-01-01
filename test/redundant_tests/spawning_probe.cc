// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Starts the program that its argument names with posix_spawn, which runs no
// fork handler, as the tests of the host scripts do, and ends as it does.
#include <stdlib.h>  // NOLINT(modernize-deprecated-headers): include-cleaner finds WEXITSTATUS here
#include <sys/wait.h>

#include <string>
#include <vector>

#include "absl/status/statusor.h"
#include "test/qemu/spawn.h"

int main(int argc, char *argv[]) {
  if (argc < 2) return 2;
  std::vector<std::string> words(argv + 1, argv + argc);
  absl::StatusOr<dcfs::SpawnResult> run = dcfs::Spawn(
      words[0], words, {.capture = dcfs::SpawnCapture::kNothing});
  if (!run.ok()) return 3;
  return WIFEXITED(run->wait_status) ? WEXITSTATUS(run->wait_status) : 4;
}
