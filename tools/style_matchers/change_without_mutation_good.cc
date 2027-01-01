// Known-good input of change_without_mutation.query: functions that change an
// object and take its Mutation, and calls that change none.
#include <fcntl.h>

#include <cstdint>

namespace bedrock {
int BackingFsync(int fd);
int BackingStatx(int dir, const char *path);
int BackingUnlinkat(int dir, const char *path, int flags);
int BackingOpenat(int dir, const char *path, int flags, int mode = 0);
int BackingIoctl(int fd, uint64_t request, void *arg);
}  // namespace bedrock

namespace co::syscalls {
int poll_add(int fd, int events);
}  // namespace co::syscalls

namespace dcfs {

class Mutation {};
using Change = Mutation;

constexpr int kLook = O_PATH | O_NOFOLLOW;

template <class F>
int AsCaller(F f) {
  return f();
}

int Remove(const Mutation &, int dir) {
  return bedrock::BackingUnlinkat(dir, "a", 0);
}

int RemoveAsCaller(const Mutation &, int dir) {
  return AsCaller([&] { return bedrock::BackingUnlinkat(dir, "a", 0); });
}

int Open(const Mutation &, int dir, int flags) {
  return bedrock::BackingOpenat(dir, "a", flags | O_CREAT, 0600);
}

int Set(const Mutation &, int fd, uint64_t request) {
  return bedrock::BackingIoctl(fd, request, nullptr);
}

int SetAs(const Change &, int fd) {
  return bedrock::BackingIoctl(fd, 1, nullptr);
}

int Look(int dir, int mode) {
  return bedrock::BackingOpenat(dir, "a", kLook, mode);
}

int Read(int dir) {
  int fd = bedrock::BackingOpenat(dir, "a", O_RDONLY | O_CLOEXEC);
  return bedrock::BackingStatx(dir, "a") + bedrock::BackingFsync(fd);
}

int Wait(int fd) { return co::syscalls::poll_add(fd, 1); }

}  // namespace dcfs
