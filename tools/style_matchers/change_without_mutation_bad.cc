// Known-bad input of change_without_mutation.query: functions that change an
// object on the backing filesystem, or may, and take no Mutation. The wrappers
// and Mutation here stand in for bedrock/backing_syscalls.h, ringwork and
// dcfs/metadata_cache.h; the matcher names the real ones.
#include <fcntl.h>

#include <cstdint>

namespace bedrock {
int BackingUnlinkat(int dir, const char *path, int flags);
int BackingOpenat(int dir, const char *path, int flags, int mode = 0);
int BackingIoctl(int fd, uint64_t request, void *arg);
template <uint64_t kRequest>
int BackingIoctl(int fd);
// One that the matcher does not know.
int BackingExchangeRange(int fd, int other);
}  // namespace bedrock

namespace co::syscalls {
int openat(int dir, const char *path, int flags);
int renameat2(int dir, const char *from, const char *to);
}  // namespace co::syscalls

namespace dcfs {

class Mutation {};

constexpr int kMake = O_WRONLY | O_CREAT;
constexpr int kMakeToo = kMake | O_CLOEXEC;

struct Flags {
  int open = 0;
};

template <class F>
int AsCaller(F f) {
  return f();
}

int Remove(int dir) {
  return bedrock::BackingUnlinkat(dir, "a", 0);  // HIT
}

int RemoveAsCaller(int dir) {
  return AsCaller([&] { return bedrock::BackingUnlinkat(dir, "a", 0); });  // HIT
}

int (*Remover())(int, const char *, int) {
  return &bedrock::BackingUnlinkat;  // HIT
}

// A copy is no promise that the caller's has not ended.
int WithACopy(int dir, Mutation) {
  return bedrock::BackingUnlinkat(dir, "a", 0);  // HIT
}

int New(int fd, int other) {
  return bedrock::BackingExchangeRange(fd, other);  // HIT
}

int Rename(int dir) {
  return co::syscalls::renameat2(dir, "a", "b");  // HIT
}

int Create(int dir) {
  return bedrock::BackingOpenat(dir, "a", O_WRONLY | O_CREAT, 0600);  // HIT
}

int Empty(int dir) {
  return co::syscalls::openat(dir, "a", O_WRONLY | O_TRUNC);  // HIT
}

int Unnamed(int dir) {
  return bedrock::BackingOpenat(dir, ".", O_TMPFILE | O_RDWR, 0600);  // HIT
}

int OnlyCreate(int dir) {
  return bedrock::BackingOpenat(dir, "a", O_CREAT, 0600);  // HIT
}

int Given(int dir, int flags) {
  return bedrock::BackingOpenat(dir, "a", flags);  // HIT
}

int GivenInPart(int dir, const Flags &flags) {
  return bedrock::BackingOpenat(dir, "a", flags.open | O_CLOEXEC);  // HIT
}

int Named(int dir) {
  return bedrock::BackingOpenat(dir, "a", kMake, 0600);  // HIT
}

int NamedTwice(int dir) {
  return bedrock::BackingOpenat(dir, "a", kMakeToo, 0600);  // HIT
}

int Ask(int fd, uint64_t request) {
  return bedrock::BackingIoctl(fd, request, nullptr);  // HIT
}

int AskOne(int fd) {
  return bedrock::BackingIoctl<1>(fd);  // HIT
}

}  // namespace dcfs
