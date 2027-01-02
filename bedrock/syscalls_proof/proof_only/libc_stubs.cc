// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The C library's calls that bedrock/syscalls.cc makes, for crux-llvm: each
// keeps what it was given (libc_calls.h) and answers in any of the ways that it
// may: -1 and any errno, or what it is for. errno is any number after a call
// that did not fail, as POSIX has it.
// include-cleaner attributes EUCLEAN, sigset_t, struct iovec and SOL_SOCKET to
// these.
#include <asm-generic/errno.h>
#include <asm-generic/socket.h>
#include <bits/types/sigset_t.h>
#include <bits/types/struct_iovec.h>
#include <fcntl.h>
#include <linux/mount.h>
#include <linux/openat2.h>
// NOLINTNEXTLINE(modernize-deprecated-headers): struct sigaction's header
#include <signal.h>
#include <sys/poll.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <limits>
#include <span>

#include "absl/base/attributes.h"
#include "absl/base/nullability.h"
#include "bedrock/proof/crucible.h"
#include "bedrock/proof/proved_test.h"
#include "bedrock/span_of.h"
#include "bedrock/syscalls_proof/libc_calls.h"

namespace bedrock {
namespace {

constexpr uint32_t kMaxErrno = 4095;  // include/linux/err.h (Linux v6.18)

int g_errno __asm__("proof_errno");

int AnyErrno() {
  uint32_t error = Any32UpTo("errno", kMaxErrno);
  CrucibleAssume(static_cast<uint8_t>(error != 0), __FILE__, __LINE__);
  return static_cast<int>(error);
}

constexpr uint64_t kMostInt = std::numeric_limits<int>::max();
constexpr uint64_t kMostLong = std::numeric_limits<int64_t>::max();
// From -4095 on, the C library takes what the kernel answers for an errno.
constexpr uint64_t kLeastErrno = -uint64_t{kMaxErrno};

// Whether a call may answer with a negative number other than -1.
enum class Damaged { kNever, kSometimes };

// The answer to `call`: -1, or one from 0 to `most`, which is no negative
// number, or that of something damaged, which the wrapper makes an EUCLEAN.
int64_t Answer(const LibcCall &call, uint64_t most,
               Damaged damaged = Damaged::kNever) {
  ++g_libc.calls;
  g_libc.last = call;
  if (Either("fails")) {
    g_libc.error = AnyErrno();
    g_libc.answer = -1;
    g_errno = g_libc.error;
    return -1;
  }
  uint64_t answer = Any64("answer");
  bool negative = damaged == Damaged::kSometimes && answer < kLeastErrno &&
                  answer > kMostLong;
  CrucibleAssume(
      static_cast<uint8_t>(negative || (answer <= most && answer <= kMostLong)),
      __FILE__, __LINE__);
  g_libc.error = negative ? EUCLEAN : 0;
  g_libc.answer = static_cast<int64_t>(answer);
  g_errno = static_cast<int>(Any32("errno of a success"));
  return g_libc.answer;
}

// The most that a call for an extended attribute, or for their names, answers:
// a count of 0 asks for the size (fs/xattr.c:do_getxattr, Linux v6.18).
uint64_t MostOfValue(size_t count) { return count == 0 ? kMostLong : count; }

// A text as one number: its first byte and the one after. 0 for none.
uint64_t Text(const void *absl_nullable text) {
  if (text == nullptr) return 0;
  std::span<const unsigned char> bytes =
      SpanOf(static_cast<const unsigned char *>(text), 2);
  constexpr int kByte = 8;
  return uint64_t{bytes[0]} | uint64_t{bytes[1]} << kByte;
}

int Done(const LibcCall &call) { return static_cast<int>(Answer(call, 0)); }
// `call` fills the struct at `out`, if any, of which the first number is
// looked at.
int Filled(const LibcCall &call, void *absl_nullable out) {
  int done = Done(call);
  if (done != 0 || out == nullptr) return done;
  g_libc.filled = Any64("filled");
  // A struct of characters is aligned for no number.
  Store(SpanOf(static_cast<char *>(out), sizeof(g_libc.filled)), g_libc.filled);
  return done;
}
int Number(const LibcCall &call) {
  return static_cast<int>(Answer(call, kMostInt));
}

// A text of the C library's, which the caller frees.
void *absl_nullable NewText(const LibcCall &call) {
  if (Done(call) != 0) return nullptr;
  void *made = ::malloc(2);
  std::span<char> text = SpanOf(static_cast<char *>(made), 2);
  text[0] = static_cast<char>(Any32("letter"));
  text[1] = '\0';
  g_libc.filled = static_cast<unsigned char>(text[0]);
  return text.data();
}

}  // namespace

// NOLINTBEGIN(misc-use-internal-linkage): the linker resolves these names, as
// the C library's (the `__asm__` of each).
int *absl_nonnull ErrnoLocation() __asm__("__errno_location");
int *absl_nonnull ErrnoLocation() { return &g_errno; }

int LibcClose(int fd) __asm__("close");
int LibcClose(int fd) {
  ++g_libc.closes;
  g_libc.closed_before = g_libc.closed;
  g_libc.closed = fd;
  if (!Either("close fails")) return 0;
  g_errno = AnyErrno();
  g_libc.close_error = g_errno;
  return -1;
}

ssize_t LibcRead(int fd, void *absl_nullable buffer,
                 size_t count) __asm__("read");
ssize_t LibcRead(int fd, void *absl_nullable buffer, size_t count) {
  ssize_t answer = Answer(CallOf(Libc::kRead, fd, buffer, count), count);
  if (g_libc.reads && answer > 0) {
    g_libc.filled = Any32("filled");
    *static_cast<uint32_t *>(buffer) = static_cast<uint32_t>(g_libc.filled);
  }
  return answer;
}
ssize_t LibcWrite(int fd, const void *absl_nullable buffer,
                  size_t count) __asm__("write");
ssize_t LibcWrite(int fd, const void *absl_nullable buffer, size_t count) {
  return Answer(CallOf(Libc::kWrite, fd, buffer, count), count);
}
ssize_t LibcPread(int fd, void *absl_nullable buffer, size_t count,
                  off_t offset) __asm__("pread64");
ssize_t LibcPread(int fd, void *absl_nullable buffer, size_t count,
                  off_t offset) {
  return Answer(CallOf(Libc::kPread, fd, buffer, count, offset), count);
}
ssize_t LibcPwrite(int fd, const void *absl_nullable buffer, size_t count,
                   off_t offset) __asm__("pwrite64");
ssize_t LibcPwrite(int fd, const void *absl_nullable buffer, size_t count,
                   off_t offset) {
  return Answer(CallOf(Libc::kPwrite, fd, buffer, count, offset), count);
}
ssize_t LibcSend(int fd, const void *absl_nullable buffer, size_t count,
                 int flags) __asm__("send");
ssize_t LibcSend(int fd, const void *absl_nullable buffer, size_t count,
                 int flags) {
  return Answer(CallOf(Libc::kSend, fd, buffer, count, flags), count);
}
ssize_t LibcReadv(int fd, const void *absl_nullable parts,
                  int count) __asm__("readv");
ssize_t LibcReadv(int fd, const void *absl_nullable parts, int count) {
  return Answer(CallOf(Libc::kReadv, fd, parts, count), kMostLong);
}
ssize_t LibcWritev(int fd, const void *absl_nullable parts,
                   int count) __asm__("writev");
ssize_t LibcWritev(int fd, const void *absl_nullable parts, int count) {
  return Answer(CallOf(Libc::kWritev, fd, parts, count), kMostLong);
}
ssize_t LibcPreadv(int fd, const void *absl_nullable parts, int count,
                   off_t offset) __asm__("preadv64");
ssize_t LibcPreadv(int fd, const void *absl_nullable parts, int count,
                   off_t offset) {
  return Answer(CallOf(Libc::kPreadv, fd, parts, count, offset), kMostLong);
}
ssize_t LibcPwritev(int fd, const void *absl_nullable parts, int count,
                    off_t offset) __asm__("pwritev64");
ssize_t LibcPwritev(int fd, const void *absl_nullable parts, int count,
                    off_t offset) {
  return Answer(CallOf(Libc::kPwritev, fd, parts, count, offset), kMostLong);
}
ssize_t LibcPreadv2(int fd, const void *absl_nullable parts, int count,
                    off_t offset, int flags) __asm__("preadv64v2");
ssize_t LibcPreadv2(int fd, const void *absl_nullable parts, int count,
                    off_t offset, int flags) {
  return Answer(CallOf(Libc::kPreadv2, fd, parts, count, offset, flags),
                kMostLong);
}
ssize_t LibcPwritev2(int fd, const void *absl_nullable parts, int count,
                     off_t offset, int flags) __asm__("pwritev64v2");
ssize_t LibcPwritev2(int fd, const void *absl_nullable parts, int count,
                     off_t offset, int flags) {
  return Answer(CallOf(Libc::kPwritev2, fd, parts, count, offset, flags),
                kMostLong);
}
int64_t LibcGetdents64(int fd, void *absl_nullable buffer,
                       size_t count) __asm__("proof_getdents64");
int64_t LibcGetdents64(int fd, void *absl_nullable buffer, size_t count) {
  return Answer(CallOf(Libc::kGetdents64, fd, buffer, count), count);
}
off_t LibcLseek(int fd, off_t offset, int whence) __asm__("lseek64");
off_t LibcLseek(int fd, off_t offset, int whence) {
  return Answer(CallOf(Libc::kLseek, fd, offset, whence), kMostLong);
}
ssize_t LibcCopyFileRange(int from, const off_t *absl_nonnull at, int to,
                          const off_t *absl_nonnull to_at, size_t count,
                          unsigned int flags) __asm__("copy_file_range");
ssize_t LibcCopyFileRange(int from, const off_t *absl_nonnull at, int to,
                          const off_t *absl_nonnull to_at, size_t count,
                          unsigned int flags) {
  return Answer(
      CallOf(Libc::kCopyFileRange, from, *at, to, *to_at, count, flags), count);
}
ssize_t LibcReadlinkat(int fd, const void *absl_nonnull path,
                       void *absl_nullable buffer,
                       size_t count) __asm__("readlinkat");
ssize_t LibcReadlinkat(int fd, const void *absl_nonnull path,
                       void *absl_nullable buffer, size_t count) {
  return Answer(CallOf(Libc::kReadlinkat, fd, Text(path), buffer, count),
                count);
}
ssize_t LibcFgetxattr(int fd, const void *absl_nonnull name,
                      void *absl_nullable value,
                      size_t count) __asm__("fgetxattr");
ssize_t LibcFgetxattr(int fd, const void *absl_nonnull name,
                      void *absl_nullable value, size_t count) {
  return Answer(CallOf(Libc::kFgetxattr, fd, Text(name), value, count),
                MostOfValue(count), Damaged::kSometimes);
}
ssize_t LibcFlistxattr(int fd, void *absl_nullable list,
                       size_t count) __asm__("flistxattr");
ssize_t LibcFlistxattr(int fd, void *absl_nullable list, size_t count) {
  return Answer(CallOf(Libc::kFlistxattr, fd, list, count), MostOfValue(count));
}
ssize_t LibcGetxattr(const void *absl_nonnull path,
                     const void *absl_nonnull name, void *absl_nullable value,
                     size_t count) __asm__("getxattr");
ssize_t LibcGetxattr(const void *absl_nonnull path,
                     const void *absl_nonnull name, void *absl_nullable value,
                     size_t count) {
  return Answer(CallOf(Libc::kGetxattr, Text(path), Text(name), value, count),
                MostOfValue(count), Damaged::kSometimes);
}
ssize_t LibcListxattr(const void *absl_nonnull path, void *absl_nullable list,
                      size_t count) __asm__("listxattr");
ssize_t LibcListxattr(const void *absl_nonnull path, void *absl_nullable list,
                      size_t count) {
  return Answer(CallOf(Libc::kListxattr, Text(path), list, count),
                MostOfValue(count));
}
int LibcFcntl(int fd, int command, int argument) __asm__("proof_fcntl");
int LibcFcntl(int fd, int command, int argument) {
  return Number(CallOf(Libc::kFcntl, fd, command, argument));
}
int LibcFcntlLock(int fd, int command,
                  struct flock *absl_nonnull lock) __asm__("proof_fcntl_lock");
int LibcFcntlLock(int fd, int command, struct flock *absl_nonnull lock) {
  return Filled(LockCallOf(fd, command, *lock), lock);
}
int LibcOpen(const void *absl_nonnull path, int flags,
             mode_t mode) __asm__("proof_open");
int LibcOpen(const void *absl_nonnull path, int flags, mode_t mode) {
  return Number(CallOf(Libc::kOpen, Text(path), flags, mode));
}
int LibcOpenat(int fd, const void *absl_nonnull path, int flags,
               mode_t mode) __asm__("proof_openat");
int LibcOpenat(int fd, const void *absl_nonnull path, int flags, mode_t mode) {
  return Number(CallOf(Libc::kOpenat, fd, Text(path), flags, mode));
}
int LibcOpenTree(int fd, const void *absl_nonnull path,
                 unsigned int flags) __asm__("open_tree");
int LibcOpenTree(int fd, const void *absl_nonnull path, unsigned int flags) {
  return Number(CallOf(Libc::kOpenTree, fd, Text(path), flags));
}
int LibcFspick(int fd, const void *absl_nonnull path,
               unsigned int flags) __asm__("fspick");
int LibcFspick(int fd, const void *absl_nonnull path, unsigned int flags) {
  return Number(CallOf(Libc::kFspick, fd, Text(path), flags));
}
int LibcFsopen(const void *absl_nonnull name,
               unsigned int flags) __asm__("fsopen");
int LibcFsopen(const void *absl_nonnull name, unsigned int flags) {
  return Number(CallOf(Libc::kFsopen, Text(name), flags));
}
int LibcFsmount(int fd, unsigned int flags,
                unsigned int attributes) __asm__("fsmount");
int LibcFsmount(int fd, unsigned int flags, unsigned int attributes) {
  return Number(CallOf(Libc::kFsmount, fd, flags, attributes));
}
// The file's name instead of the pattern, of which one byte is looked at.
int LibcMkostemp(void *absl_nonnull pattern, int flags) __asm__("mkostemp64");
int LibcMkostemp(void *absl_nonnull pattern, int flags) {
  int fd = Number(CallOf(Libc::kMkostemp, Text(pattern), flags));
  if (fd != -1) *static_cast<char *>(pattern) = 'd';
  return fd;
}
int64_t LibcPidfdOpen(pid_t pid,
                      unsigned int flags) __asm__("proof_pidfd_open");
int64_t LibcPidfdOpen(pid_t pid, unsigned int flags) {
  return Number(CallOf(Libc::kPidfdOpen, pid, flags));
}
int64_t LibcPidfdGetfd(int fd, int target,
                       unsigned int flags) __asm__("proof_pidfd_getfd");
int64_t LibcPidfdGetfd(int fd, int target, unsigned int flags) {
  return Number(CallOf(Libc::kPidfdGetfd, fd, target, flags));
}
int LibcSignalfd(int fd, const void *absl_nullable mask,
                 int flags) __asm__("signalfd");
int LibcSignalfd(int fd, const void *absl_nullable mask, int flags) {
  return Number(CallOf(Libc::kSignalfd, fd, mask, flags));
}
int LibcInotifyInit1(int flags) __asm__("inotify_init1");
int LibcInotifyInit1(int flags) {
  return Number(CallOf(Libc::kInotifyInit1, flags));
}
int LibcInotifyAddWatch(int fd, const void *absl_nonnull path,
                        uint32_t mask) __asm__("inotify_add_watch");
int LibcInotifyAddWatch(int fd, const void *absl_nonnull path, uint32_t mask) {
  return Number(CallOf(Libc::kInotifyAddWatch, fd, Text(path), mask));
}
int LibcFanotifyInit(unsigned int flags,
                     unsigned int event_f_flags) __asm__("fanotify_init");
int LibcFanotifyInit(unsigned int flags, unsigned int event_f_flags) {
  return Number(CallOf(Libc::kFanotifyInit, flags, event_f_flags));
}
int LibcFanotifyMark(int fd, unsigned int flags, uint64_t mask, int dirfd,
                     const void *absl_nullable path) __asm__("fanotify_mark");
int LibcFanotifyMark(int fd, unsigned int flags, uint64_t mask, int dirfd,
                     const void *absl_nullable path) {
  return Done(CallOf(Libc::kFanotifyMark, fd, flags, mask, dirfd, Text(path)));
}
int LibcEventfd(unsigned int value, int flags) __asm__("eventfd");
int LibcEventfd(unsigned int value, int flags) {
  return Number(CallOf(Libc::kEventfd, value, flags));
}
int LibcOpenByHandleAt(int fd, const void *absl_nullable handle,
                       int flags) __asm__("open_by_handle_at");
int LibcOpenByHandleAt(int fd, const void *absl_nullable handle, int flags) {
  return Number(CallOf(Libc::kOpenByHandleAt, fd, handle, flags));
}
pid_t LibcSetsid() __asm__("setsid");
pid_t LibcSetsid() { return Number(CallOf(Libc::kSetsid)); }
int LibcFsync(int fd) __asm__("fsync");
int LibcFsync(int fd) { return Done(CallOf(Libc::kFsync, fd)); }
int LibcFdatasync(int fd) __asm__("fdatasync");
int LibcFdatasync(int fd) { return Done(CallOf(Libc::kFdatasync, fd)); }
int LibcSyncfs(int fd) __asm__("syncfs");
int LibcSyncfs(int fd) { return Done(CallOf(Libc::kSyncfs, fd)); }
int LibcFchdir(int fd) __asm__("fchdir");
int LibcFchdir(int fd) { return Done(CallOf(Libc::kFchdir, fd)); }
int LibcSetns(int fd, int type) __asm__("setns");
int LibcSetns(int fd, int type) { return Done(CallOf(Libc::kSetns, fd, type)); }
int LibcUnshare(int flags) __asm__("unshare");
int LibcUnshare(int flags) { return Done(CallOf(Libc::kUnshare, flags)); }
int LibcFchmod(int fd, mode_t mode) __asm__("fchmod");
int LibcFchmod(int fd, mode_t mode) {
  return Done(CallOf(Libc::kFchmod, fd, mode));
}
int LibcFtruncate(int fd, off_t length) __asm__("ftruncate64");
int LibcFtruncate(int fd, off_t length) {
  return Done(CallOf(Libc::kFtruncate, fd, length));
}
int LibcFutimens(int fd, const void *absl_nullable times) __asm__("futimens");
int LibcFutimens(int fd, const void *absl_nullable times) {
  return Done(CallOf(Libc::kFutimens, fd, times));
}
int LibcSyncFileRange(int fd, int64_t offset, int64_t bytes,
                      unsigned int flags) __asm__("sync_file_range");
int LibcSyncFileRange(int fd, int64_t offset, int64_t bytes,
                      unsigned int flags) {
  return Done(CallOf(Libc::kSyncFileRange, fd, offset, bytes, flags));
}
int LibcFallocate(int fd, int mode, off_t offset,
                  off_t length) __asm__("fallocate64");
int LibcFallocate(int fd, int mode, off_t offset, off_t length) {
  return Done(CallOf(Libc::kFallocate, fd, mode, offset, length));
}
// It returns the error, and errno says nothing of it.
int LibcPosixFadvise(int fd, off_t offset, off_t length,
                     int advice) __asm__("posix_fadvise64");
int LibcPosixFadvise(int fd, off_t offset, off_t length, int advice) {
  Done(CallOf(Libc::kPosixFadvise, fd, offset, length, advice));
  g_errno = static_cast<int>(Any32("errno of a call that sets none"));
  return g_libc.error;
}
int LibcFsetxattr(int fd, const void *absl_nonnull name,
                  const void *absl_nullable value, size_t count,
                  int flags) __asm__("fsetxattr");
int LibcFsetxattr(int fd, const void *absl_nonnull name,
                  const void *absl_nullable value, size_t count, int flags) {
  return Done(CallOf(Libc::kFsetxattr, fd, Text(name), value, count, flags));
}
int LibcFremovexattr(int fd,
                     const void *absl_nonnull name) __asm__("fremovexattr");
int LibcFremovexattr(int fd, const void *absl_nonnull name) {
  return Done(CallOf(Libc::kFremovexattr, fd, Text(name)));
}
int LibcFsconfig(int fd, unsigned int command, const void *absl_nullable key,
                 const void *absl_nullable value, int aux) __asm__("fsconfig");
int LibcFsconfig(int fd, unsigned int command, const void *absl_nullable key,
                 const void *absl_nullable value, int aux) {
  return Done(
      CallOf(Libc::kFsconfig, fd, command, Text(key), Text(value), aux));
}
int LibcEventfdWrite(int fd, uint64_t value) __asm__("eventfd_write");
int LibcEventfdWrite(int fd, uint64_t value) {
  return Done(CallOf(Libc::kEventfdWrite, fd, value));
}
int LibcInotifyRmWatch(int fd, int watch) __asm__("inotify_rm_watch");
int LibcInotifyRmWatch(int fd, int watch) {
  return Done(CallOf(Libc::kInotifyRmWatch, fd, watch));
}
int64_t LibcPidfdSendSignal(
    int fd, int signal, const void *absl_nullable info,
    unsigned int flags) __asm__("proof_pidfd_send_signal");
int64_t LibcPidfdSendSignal(int fd, int signal, const void *absl_nullable info,
                            unsigned int flags) {
  return Done(CallOf(Libc::kPidfdSendSignal, fd, signal, info, flags));
}
int LibcMunmap(void *absl_nullable address, size_t count) __asm__("munmap");
int LibcMunmap(void *absl_nullable address, size_t count) {
  return Done(CallOf(Libc::kMunmap, address, count));
}
int LibcMsync(void *absl_nullable address, size_t count,
              int flags) __asm__("msync");
int LibcMsync(void *absl_nullable address, size_t count, int flags) {
  return Done(CallOf(Libc::kMsync, address, count, flags));
}
int LibcMlockall(int flags) __asm__("mlockall");
int LibcMlockall(int flags) { return Done(CallOf(Libc::kMlockall, flags)); }
// Any address will do: no stand-in looks at the stream.
namespace {
int g_stream = 0;
}  // namespace
extern void *absl_nonnull g_stdout __asm__("stdout");
void *absl_nonnull g_stdout = &g_stream;
int LibcFflush(void *absl_nonnull stream) __asm__("fflush");
int LibcFflush(void *absl_nonnull stream) {
  return Done(CallOf(Libc::kFflush, stream));
}
int LibcMadvise(void *absl_nullable address, size_t count,
                int advice) __asm__("madvise");
int LibcMadvise(void *absl_nullable address, size_t count, int advice) {
  return Done(CallOf(Libc::kMadvise, address, count, advice));
}
int LibcMincore(void *absl_nullable address, size_t count,
                void *absl_nullable pages) __asm__("mincore");
int LibcMincore(void *absl_nullable address, size_t count,
                void *absl_nullable pages) {
  return Done(CallOf(Libc::kMincore, address, count, pages));
}
int LibcSetresuid(uid_t real, uid_t effective,
                  uid_t saved) __asm__("setresuid");
int LibcSetresuid(uid_t real, uid_t effective, uid_t saved) {
  return Done(CallOf(Libc::kSetresuid, real, effective, saved));
}
int LibcSetresgid(gid_t real, gid_t effective,
                  gid_t saved) __asm__("setresgid");
int LibcSetresgid(gid_t real, gid_t effective, gid_t saved) {
  return Done(CallOf(Libc::kSetresgid, real, effective, saved));
}
int64_t LibcSetresuidOfThread(uid_t real, uid_t effective,
                              uid_t saved) __asm__("proof_setresuid");
int64_t LibcSetresuidOfThread(uid_t real, uid_t effective, uid_t saved) {
  return Done(CallOf(Libc::kSetresuidOfThread, real, effective, saved));
}
int64_t LibcSetresgidOfThread(gid_t real, gid_t effective,
                              gid_t saved) __asm__("proof_setresgid");
int64_t LibcSetresgidOfThread(gid_t real, gid_t effective, gid_t saved) {
  return Done(CallOf(Libc::kSetresgidOfThread, real, effective, saved));
}
int LibcPrctl(int option, uint64_t argument, uint64_t third, uint64_t fourth,
              uint64_t fifth) __asm__("proof_prctl");
int LibcPrctl(int option, uint64_t argument, uint64_t third, uint64_t fourth,
              uint64_t fifth) {
  return Done(CallOf(Libc::kPrctl, option, argument, third, fourth, fifth));
}
int LibcChroot(const void *absl_nonnull path) __asm__("chroot");
int LibcChroot(const void *absl_nonnull path) {
  return Done(CallOf(Libc::kChroot, Text(path)));
}
int LibcChdir(const void *absl_nonnull path) __asm__("chdir");
int LibcChdir(const void *absl_nonnull path) {
  return Done(CallOf(Libc::kChdir, Text(path)));
}
int LibcMkdir(const void *absl_nonnull path, mode_t mode) __asm__("mkdir");
int LibcMkdir(const void *absl_nonnull path, mode_t mode) {
  return Done(CallOf(Libc::kMkdir, Text(path), mode));
}
int LibcUnlink(const void *absl_nonnull path) __asm__("unlink");
int LibcUnlink(const void *absl_nonnull path) {
  return Done(CallOf(Libc::kUnlink, Text(path)));
}
int LibcRmdir(const void *absl_nonnull path) __asm__("rmdir");
int LibcRmdir(const void *absl_nonnull path) {
  return Done(CallOf(Libc::kRmdir, Text(path)));
}
int LibcChmod(const void *absl_nonnull path, mode_t mode) __asm__("chmod");
int LibcChmod(const void *absl_nonnull path, mode_t mode) {
  return Done(CallOf(Libc::kChmod, Text(path), mode));
}
int LibcTruncate(const void *absl_nonnull path,
                 off_t length) __asm__("truncate64");
int LibcTruncate(const void *absl_nonnull path, off_t length) {
  return Done(CallOf(Libc::kTruncate, Text(path), length));
}
int LibcUmount2(const void *absl_nonnull path, int flags) __asm__("umount2");
int LibcUmount2(const void *absl_nonnull path, int flags) {
  return Done(CallOf(Libc::kUmount2, Text(path), flags));
}
int LibcSymlink(const void *absl_nonnull target,
                const void *absl_nonnull path) __asm__("symlink");
int LibcSymlink(const void *absl_nonnull target,
                const void *absl_nonnull path) {
  return Done(CallOf(Libc::kSymlink, Text(target), Text(path)));
}
int LibcRename(const void *absl_nonnull from,
               const void *absl_nonnull to) __asm__("rename");
int LibcRename(const void *absl_nonnull from, const void *absl_nonnull to) {
  return Done(CallOf(Libc::kRename, Text(from), Text(to)));
}
int LibcFaccessat(int fd, const void *absl_nonnull path, int mode,
                  int flags) __asm__("faccessat");
int LibcFaccessat(int fd, const void *absl_nonnull path, int mode, int flags) {
  return Done(CallOf(Libc::kFaccessat, fd, Text(path), mode, flags));
}
int LibcFchmodat(int fd, const void *absl_nonnull path, mode_t mode,
                 int flags) __asm__("fchmodat");
int LibcFchmodat(int fd, const void *absl_nonnull path, mode_t mode,
                 int flags) {
  return Done(CallOf(Libc::kFchmodat, fd, Text(path), mode, flags));
}
int64_t LibcFchmodat2(int fd, const void *absl_nonnull path, mode_t mode,
                      int flags) __asm__("proof_fchmodat2");
int64_t LibcFchmodat2(int fd, const void *absl_nonnull path, mode_t mode,
                      int flags) {
  return Done(CallOf(Libc::kFchmodat2, fd, Text(path), mode, flags));
}
int LibcUtimensat(int fd, const void *absl_nonnull path,
                  const void *absl_nullable times,
                  int flags) __asm__("utimensat");
int LibcUtimensat(int fd, const void *absl_nonnull path,
                  const void *absl_nullable times, int flags) {
  return Done(CallOf(Libc::kUtimensat, fd, Text(path), times, flags));
}
int LibcUnlinkat(int fd, const void *absl_nonnull path,
                 int flags) __asm__("unlinkat");
int LibcUnlinkat(int fd, const void *absl_nonnull path, int flags) {
  return Done(CallOf(Libc::kUnlinkat, fd, Text(path), flags));
}
int LibcMkdirat(int fd, const void *absl_nonnull path,
                mode_t mode) __asm__("mkdirat");
int LibcMkdirat(int fd, const void *absl_nonnull path, mode_t mode) {
  return Done(CallOf(Libc::kMkdirat, fd, Text(path), mode));
}
int LibcMknodat(int fd, const void *absl_nonnull path, mode_t mode,
                dev_t device) __asm__("mknodat");
int LibcMknodat(int fd, const void *absl_nonnull path, mode_t mode,
                dev_t device) {
  return Done(CallOf(Libc::kMknodat, fd, Text(path), mode, device));
}
int LibcFchownat(int fd, const void *absl_nonnull path, uid_t owner,
                 gid_t group, int flags) __asm__("fchownat");
int LibcFchownat(int fd, const void *absl_nonnull path, uid_t owner,
                 gid_t group, int flags) {
  return Done(CallOf(Libc::kFchownat, fd, Text(path), owner, group, flags));
}
int LibcNameToHandleAt(int fd, const void *absl_nonnull path,
                       void *absl_nullable handle, void *absl_nullable mount,
                       int flags) __asm__("name_to_handle_at");
int LibcNameToHandleAt(int fd, const void *absl_nonnull path,
                       void *absl_nullable handle, void *absl_nullable mount,
                       int flags) {
  return Done(
      CallOf(Libc::kNameToHandleAt, fd, Text(path), handle, mount, flags));
}
int LibcSymlinkat(const void *absl_nonnull target, int fd,
                  const void *absl_nonnull path) __asm__("symlinkat");
int LibcSymlinkat(const void *absl_nonnull target, int fd,
                  const void *absl_nonnull path) {
  return Done(CallOf(Libc::kSymlinkat, Text(target), fd, Text(path)));
}
int LibcLinkat(int from_fd, const void *absl_nonnull from, int to_fd,
               const void *absl_nonnull to, int flags) __asm__("linkat");
int LibcLinkat(int from_fd, const void *absl_nonnull from, int to_fd,
               const void *absl_nonnull to, int flags) {
  return Done(
      CallOf(Libc::kLinkat, from_fd, Text(from), to_fd, Text(to), flags));
}
int LibcRenameat2(int from_fd, const void *absl_nonnull from, int to_fd,
                  const void *absl_nonnull to,
                  unsigned int flags) __asm__("renameat2");
int LibcRenameat2(int from_fd, const void *absl_nonnull from, int to_fd,
                  const void *absl_nonnull to, unsigned int flags) {
  return Done(
      CallOf(Libc::kRenameat2, from_fd, Text(from), to_fd, Text(to), flags));
}
int LibcMoveMount(int from_fd, const void *absl_nonnull from, int to_fd,
                  const void *absl_nonnull to,
                  unsigned int flags) __asm__("move_mount");
int LibcMoveMount(int from_fd, const void *absl_nonnull from, int to_fd,
                  const void *absl_nonnull to, unsigned int flags) {
  return Done(
      CallOf(Libc::kMoveMount, from_fd, Text(from), to_fd, Text(to), flags));
}
int LibcSetxattr(const void *absl_nonnull path, const void *absl_nonnull name,
                 const void *absl_nullable value, size_t count,
                 int flags) __asm__("setxattr");
int LibcSetxattr(const void *absl_nonnull path, const void *absl_nonnull name,
                 const void *absl_nullable value, size_t count, int flags) {
  return Done(
      CallOf(Libc::kSetxattr, Text(path), Text(name), value, count, flags));
}
int LibcRemovexattr(const void *absl_nonnull path,
                    const void *absl_nonnull name) __asm__("removexattr");
int LibcRemovexattr(const void *absl_nonnull path,
                    const void *absl_nonnull name) {
  return Done(CallOf(Libc::kRemovexattr, Text(path), Text(name)));
}
int LibcMount(const void *absl_nullable source, const void *absl_nonnull target,
              const void *absl_nullable type, uint64_t flags,
              const void *absl_nullable data) __asm__("mount");
int LibcMount(const void *absl_nullable source, const void *absl_nonnull target,
              const void *absl_nullable type, uint64_t flags,
              const void *absl_nullable data) {
  return Done(CallOf(Libc::kMount, Text(source), Text(target), Text(type),
                     flags, data));
}
int LibcQuotactl(int command, const void *absl_nullable special, int id,
                 void *absl_nullable data) __asm__("quotactl");
int LibcQuotactl(int command, const void *absl_nullable special, int id,
                 void *absl_nullable data) {
  return Done(CallOf(Libc::kQuotactl, command, Text(special), id, data));
}
// The path and the first argument count as their first bytes.
int64_t LibcExecveat(int fd, const void *absl_nonnull path,
                     const void *absl_nonnull arguments,
                     const void *absl_nullable environment,
                     int flags) __asm__("proof_execveat");
int64_t LibcExecveat(int fd, const void *absl_nonnull path,
                     const void *absl_nonnull arguments,
                     const void *absl_nullable environment, int flags) {
  std::span<const void *const> given =
      SpanOf(static_cast<const void *const *>(arguments), 2);
  auto first = [](const void *absl_nonnull text) {
    return *static_cast<const unsigned char *>(text);
  };
  return Done(CallOf(Libc::kExecveat, fd, first(path), first(given[0]),
                     given[1], environment, flags));
}
int64_t LibcQuotactlFd(int fd, int command, int id,
                       void *absl_nullable data) __asm__("proof_quotactl_fd");
int64_t LibcQuotactlFd(int fd, int command, int id, void *absl_nullable data) {
  return Done(CallOf(Libc::kQuotactlFd, fd, command, id, data));
}
int LibcStat(const void *absl_nonnull path,
             void *absl_nonnull out) __asm__("stat64");
int LibcStat(const void *absl_nonnull path, void *absl_nonnull out) {
  return Filled(CallOf(Libc::kStat, Text(path)), out);
}
int LibcStatfs(const void *absl_nonnull path,
               void *absl_nonnull out) __asm__("statfs64");
int LibcStatfs(const void *absl_nonnull path, void *absl_nonnull out) {
  return Filled(CallOf(Libc::kStatfs, Text(path)), out);
}
int LibcFstat(int fd, void *absl_nonnull out) __asm__("fstat64");
int LibcFstat(int fd, void *absl_nonnull out) {
  return Filled(CallOf(Libc::kFstat, fd), out);
}
int LibcFstatfs(int fd, void *absl_nonnull out) __asm__("fstatfs64");
int LibcFstatfs(int fd, void *absl_nonnull out) {
  return Filled(CallOf(Libc::kFstatfs, fd), out);
}
int LibcFstatvfs(int fd, void *absl_nonnull out) __asm__("fstatvfs64");
int LibcFstatvfs(int fd, void *absl_nonnull out) {
  return Filled(CallOf(Libc::kFstatvfs, fd), out);
}
int LibcFstatat(int fd, const void *absl_nonnull path, void *absl_nonnull out,
                int flags) __asm__("fstatat64");
int LibcFstatat(int fd, const void *absl_nonnull path, void *absl_nonnull out,
                int flags) {
  return Filled(CallOf(Libc::kFstatat, fd, Text(path), flags), out);
}
int LibcStatx(int fd, const void *absl_nonnull path, int flags,
              unsigned int mask, void *absl_nonnull out) __asm__("statx");
int LibcStatx(int fd, const void *absl_nonnull path, int flags,
              unsigned int mask, void *absl_nonnull out) {
  return Filled(CallOf(Libc::kStatx, fd, Text(path), flags, mask), out);
}
int LibcClockGettime(int clock,
                     void *absl_nonnull out) __asm__("clock_gettime");
int LibcClockGettime(int clock, void *absl_nonnull out) {
  return Filled(CallOf(Libc::kClockGettime, clock), out);
}
int LibcGetrlimit(int resource, void *absl_nonnull out) __asm__("getrlimit64");
int LibcGetrlimit(int resource, void *absl_nonnull out) {
  return Filled(CallOf(Libc::kGetrlimit, resource), out);
}
int LibcUname(void *absl_nonnull out) __asm__("uname");
int LibcUname(void *absl_nonnull out) {
  return Filled(CallOf(Libc::kUname), out);
}
int LibcEventfdRead(int fd, void *absl_nonnull out) __asm__("eventfd_read");
int LibcEventfdRead(int fd, void *absl_nonnull out) {
  return Filled(CallOf(Libc::kEventfdRead, fd), out);
}
int LibcNanosleep(const struct timespec *absl_nonnull time,
                  const void *absl_nullable rest) __asm__("nanosleep");
int LibcNanosleep(const struct timespec *absl_nonnull time,
                  const void *absl_nullable rest) {
  return Done(CallOf(Libc::kNanosleep, time->tv_sec, time->tv_nsec, rest));
}
int LibcSetrlimit(
    int resource,
    const struct rlimit *absl_nonnull limit) __asm__("setrlimit64");
int LibcSetrlimit(int resource, const struct rlimit *absl_nonnull limit) {
  return Done(
      CallOf(Libc::kSetrlimit, resource, limit->rlim_cur, limit->rlim_max));
}
int LibcMountSetattr(int fd, const void *absl_nonnull path, unsigned int flags,
                     const struct mount_attr *absl_nonnull attributes,
                     size_t size) __asm__("mount_setattr");
int LibcMountSetattr(int fd, const void *absl_nonnull path, unsigned int flags,
                     const struct mount_attr *absl_nonnull attributes,
                     size_t size) {
  return Done(CallOf(Libc::kMountSetattr, fd, Text(path), flags,
                     attributes->attr_set, attributes->attr_clr, size));
}
int64_t LibcOpenat2(int fd, const void *absl_nonnull path,
                    const struct open_how *absl_nonnull how,
                    size_t size) __asm__("proof_openat2");
int64_t LibcOpenat2(int fd, const void *absl_nonnull path,
                    const struct open_how *absl_nonnull how, size_t size) {
  return Number(CallOf(Libc::kOpenat2, fd, Text(path), how->flags, how->mode,
                       how->resolve, size));
}
ssize_t LibcProcessVmReadv(pid_t pid, const struct iovec *absl_nonnull local,
                           size_t local_count,
                           const struct iovec *absl_nonnull remote,
                           size_t remote_count,
                           size_t flags) __asm__("process_vm_readv");
ssize_t LibcProcessVmReadv(pid_t pid, const struct iovec *absl_nonnull local,
                           size_t local_count,
                           const struct iovec *absl_nonnull remote,
                           size_t remote_count, size_t flags) {
  return Answer(CallOf(Libc::kProcessVmReadv, pid, local->iov_base,
                       local->iov_len, remote->iov_base, remote->iov_len,
                       local_count + remote_count + flags),
                local->iov_len);
}
// Its answer is the errno itself.
int LibcPthreadSigmask(int how, const void *absl_nonnull set,
                       void *absl_nullable old) __asm__("pthread_sigmask");
int LibcPthreadSigmask(int how, const void *absl_nonnull set,
                       void *absl_nullable old) {
  LibcCall call = CallOf(Libc::kPthreadSigmask, how, set);
  int done = Filled(call, old);
  int answer = done == 0 ? 0 : g_libc.error;
  // Any that a call before it left.
  g_errno = AnyErrno();
  return answer;
}
int LibcSocketpair(int domain, int type, int protocol,
                   int *absl_nonnull fds) __asm__("socketpair");
int LibcSocketpair(int domain, int type, int protocol, int *absl_nonnull fds) {
  int done = Done(CallOf(Libc::kSocketpair, domain, type, protocol));
  if (done != 0) return done;
  std::span<int> pair = SpanOf(fds, 2);
  pair[0] = static_cast<int>(Any32UpTo("one", kMostInt));
  pair[1] = static_cast<int>(Any32UpTo("other", kMostInt));
  constexpr int kInt = 32;
  g_libc.filled = AsNumber(pair[0]) << kInt | AsNumber(pair[1]);
  return done;
}
int LibcPoll(struct pollfd *absl_nonnull fds, nfds_t count,
             int timeout) __asm__("poll");
int LibcPoll(struct pollfd *absl_nonnull fds, nfds_t count, int timeout) {
  std::span<struct pollfd> polled = SpanOf(fds, count);
  auto answer = static_cast<int>(
      Answer(CallOf(Libc::kPoll, polled[0].fd, int{polled[0].events},
                    count == 2 ? polled[1].fd : 0,
                    count == 2 ? polled[1].events : 0, count, timeout),
             count));
  if (answer == -1) return answer;
  // As the kernel does, it says of each what is ready, or nothing.
  g_libc.filled = 0;
  for (struct pollfd &one : polled) {
    one.revents = static_cast<int16_t>(answer == 0 ? 0 : Any32("revents"));
    constexpr int kShort = 16;
    g_libc.filled =
        g_libc.filled << kShort | static_cast<uint16_t>(one.revents);
  }
  return answer;
}

// The file's name instead of the pattern, of which one byte is looked at.
void *absl_nullable LibcMkdtemp(
    void *absl_nonnull pattern
        ABSL_ATTRIBUTE_LIFETIME_BOUND) __asm__("mkdtemp");
void *absl_nullable LibcMkdtemp(void *absl_nonnull pattern) {
  if (Done(CallOf(Libc::kMkdtemp, Text(pattern))) != 0) return nullptr;
  *static_cast<char *>(pattern) = 'd';
  return pattern;
}
void *absl_nullable LibcGetcwd(void *absl_nullable buffer,
                               size_t size) __asm__("getcwd");
void *absl_nullable LibcGetcwd(void *absl_nullable buffer, size_t size) {
  return NewText(CallOf(Libc::kGetcwd, buffer, size));
}
void *absl_nullable LibcRealpath(
    const void *absl_nonnull path,
    void *absl_nullable buffer) __asm__("realpath");
void *absl_nullable LibcRealpath(const void *absl_nonnull path,
                                 void *absl_nullable buffer) {
  return NewText(CallOf(Libc::kRealpath, Text(path), buffer));
}
// Of a target of two bytes at most, without a NUL.
ssize_t LibcReadlink(const void *absl_nonnull path, void *absl_nonnull buffer,
                     size_t size) __asm__("readlink");
ssize_t LibcReadlink(const void *absl_nonnull path, void *absl_nonnull buffer,
                     size_t size) {
  int64_t answer = Answer(CallOf(Libc::kReadlink, Text(path), size), 2);
  if (answer == -1) return answer;
  std::span<char> target = SpanOf(static_cast<char *>(buffer), 2);
  target[0] = 'a';
  target[1] = 'b';
  // One path for each size: the text is as long.
  if (answer == 0) return 0;
  if (answer == 1) return 1;
  return 2;
}

// The old handler is SIG_IGN or SIG_DFL, never a function.
int LibcSigaction(int signal, const struct sigaction *absl_nullable action,
                  struct sigaction *absl_nullable old) __asm__("sigaction");
int LibcSigaction(int signal, const struct sigaction *absl_nullable action,
                  struct sigaction *absl_nullable old) {
  LibcCall call = action == nullptr
                      ? CallOf(Libc::kSigaction, signal)
                      : CallOf(Libc::kSigaction, signal,
                               std::bit_cast<uint64_t>(action->sa_handler),
                               action->sa_flags, action->sa_mask.__val[0]);
  int done = Done(call);
  if (done == 0 && old != nullptr) {
    old->sa_handler = Either("ignored") ? SIG_IGN : SIG_DFL;
    g_libc.filled = std::bit_cast<uint64_t>(old->sa_handler);
  }
  return done;
}
int LibcSigemptyset(sigset_t *absl_nonnull set) __asm__("sigemptyset");
int LibcSigemptyset(sigset_t *absl_nonnull set) {
  *set = {};
  return 0;
}
// At any address, or MAP_FAILED.
void *absl_nonnull LibcMmap(void *absl_nullable address, size_t count,
                            int protection, int flags, int fd,
                            off_t offset) __asm__("mmap64");
void *absl_nonnull LibcMmap(void *absl_nullable address, size_t count,
                            int protection, int flags, int fd, off_t offset) {
  return std::bit_cast<void *>(
      Answer(CallOf(Libc::kMmap, address, count, protection, flags, fd, offset),
             kMostLong));
}
int LibcIoctl(int fd, uint64_t request) __asm__("proof_ioctl");
int LibcIoctl(int fd, uint64_t request) {
  return Number(CallOf(Libc::kIoctl, fd, request));
}
// What it was asked, and the numbers that the wrappers look at.
int64_t LibcStatmount(const struct mnt_id_req *absl_nonnull request,
                      struct statmount *absl_nonnull out, size_t size,
                      unsigned int flags) __asm__("proof_statmount");
int64_t LibcStatmount(const struct mnt_id_req *absl_nonnull request,
                      struct statmount *absl_nonnull out, size_t size,
                      unsigned int flags) {
  int done = Done(CallOf(Libc::kStatmount, request->size, request->mnt_id,
                         request->param, size, flags));
  if (done != 0) return done;
  g_libc.filled = Any64("filled");
  out->mnt_attr = g_libc.filled;
  g_libc.superblock = Any32("superblock");
  out->sb_flags = g_libc.superblock;
  return done;
}

// A message without descriptors, or with one header of up to two of them, or
// with one of another kind.
ssize_t LibcRecvmsg(int fd, struct msghdr *absl_nonnull message,
                    int flags) __asm__("recvmsg");
ssize_t LibcRecvmsg(int fd, struct msghdr *absl_nonnull message, int flags) {
  int64_t answer =
      Answer(CallOf(Libc::kRecvmsg, fd, message->msg_iov->iov_base,
                    message->msg_iov->iov_len, message->msg_iovlen, flags),
             message->msg_iov->iov_len);
  if (answer == -1) return answer;
  g_libc.cut = Either("cut");
  // MSG_CMSG_CLOEXEC comes back too (net/socket.c:____sys_recvmsg, v6.18).
  auto others = static_cast<int>(Any32("other flags")) & ~MSG_CTRUNC;
  message->msg_flags = g_libc.cut ? others | MSG_CTRUNC : others;
  size_t room = message->msg_controllen;
  message->msg_controllen = 0;
  if (!Either("control") || room < CMSG_LEN(0)) return answer;
  uint32_t numbers = Either("two") ? 2 : 1;
  if (CMSG_LEN(numbers * sizeof(int)) > room) return answer;
  auto *header = static_cast<struct cmsghdr *>(message->msg_control);
  header->cmsg_level = SOL_SOCKET;
  header->cmsg_type = Either("rights") ? SCM_RIGHTS : SCM_CREDENTIALS;
  header->cmsg_len = CMSG_LEN(numbers * sizeof(int));
  message->msg_controllen = header->cmsg_len;
  std::span<int> data =
      SpanOf(reinterpret_cast<int *>(CMSG_DATA(header)), numbers);
  g_libc.filled = 0;
  for (int &one : data) {
    one = static_cast<int>(Any32UpTo("one", kMostInt));
    constexpr int kInt = 32;
    g_libc.filled = g_libc.filled << kInt | static_cast<uint32_t>(one);
  }
  if (header->cmsg_type == SCM_RIGHTS) g_libc.received = numbers;
  return answer;
}
// The header after `header`, of which this message has none.
struct cmsghdr *absl_nullable LibcCmsgNxthdr(
    struct msghdr *absl_nonnull,
    struct cmsghdr *absl_nonnull) __asm__("__cmsg_nxthdr");
struct cmsghdr *absl_nullable LibcCmsgNxthdr(struct msghdr *absl_nonnull,
                                             struct cmsghdr *absl_nonnull) {
  return nullptr;
}
ssize_t LibcSendmsg(int fd, const struct msghdr *absl_nonnull message,
                    int flags) __asm__("sendmsg");
ssize_t LibcSendmsg(int fd, const struct msghdr *absl_nonnull message,
                    int flags) {
  uint64_t sent = 0;
  if (message->msg_controllen != 0) {
    // As the kernel reads it: the one header, and the numbers behind it.
    const auto *header =
        static_cast<const struct cmsghdr *>(message->msg_control);
    if (header->cmsg_level == SOL_SOCKET && header->cmsg_type == SCM_RIGHTS &&
        header->cmsg_len <= message->msg_controllen) {
      size_t count = (header->cmsg_len - CMSG_LEN(0)) / sizeof(int);
      for (int one :
           SpanOf(reinterpret_cast<const int *>(CMSG_DATA(header)), count)) {
        constexpr int kInt = 32;
        sent = sent << kInt | static_cast<uint32_t>(one);
      }
    }
  }
  return Answer(
      CallOf(Libc::kSendmsg, fd, message->msg_iov->iov_base,
             message->msg_iov->iov_len, message->msg_iovlen, sent, flags),
      message->msg_iov->iov_len);
}
// NOLINTEND(misc-use-internal-linkage)

}  // namespace bedrock
