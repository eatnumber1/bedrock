// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Has the kernel hold about 100 MiB for it, in sockets that nobody reads. Then
// it works for ever, and says so after its first second.
#include <sys/resource.h>
#include <sys/socket.h>

#include <array>
#include <ctime>
#include <iostream>

namespace {

void FillSockets() {
  // chosen: fewer than the 1024 descriptors that a process may have.
  constexpr int kPairs = 500;
  for (int i = 0; i < kPairs; ++i) {
    std::array<int, 2> pair = {};
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0, pair.data()) != 0) {
      return;
    }
    // The kernel keeps some hundred bytes for each byte that is sent alone.
    while (send(pair[0], "", 1, 0) == 1) {
    }
  }
}

time_t SecondsWorked() {
  timespec worked = {};
  clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &worked);
  return worked.tv_sec;
}

}  // namespace

int main() {
  FillSockets();
  rlimit work = {};
  if (getrlimit(RLIMIT_CPU, &work) != 0 || work.rlim_max == RLIM_INFINITY) {
    std::cout << "has no limit" << std::endl;
    return 1;
  }
  while (SecondsWorked() < 1) {
  }
  // The signal of that second comes before the next.
  timespec until = {};
  clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &until);
  constexpr int kHalf = 500'000'000;
  while (SecondsWorked() < 2 && until.tv_nsec < kHalf) {
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &until);
  }
  std::cout << "goes on" << std::endl;
  while (SecondsWorked() >= 0) {
  }
  return 0;
}
