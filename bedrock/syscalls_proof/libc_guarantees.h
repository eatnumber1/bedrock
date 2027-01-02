// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What the C library's calls answer (bedrock/guarantee.h), for what proves over
// them. Nothing proves it: it is owed (LIBC_STAND_IN in BUILD.bazel).
#ifndef BEDROCK_SYSCALLS_PROOF_LIBC_GUARANTEES_H_
#define BEDROCK_SYSCALLS_PROOF_LIBC_GUARANTEES_H_

#include <bits/types/sigset_t.h>
#include <bits/types/struct_iovec.h>
#include <fcntl.h>
#include <linux/btrfs.h>
#include <linux/fs.h>
#include <linux/loop.h>
#include <linux/mount.h>
#include <linux/nsfs.h>
#include <linux/openat2.h>
#include <linux/prctl.h>
#include <linux/random.h>
#include <linux/stat.h>
// NOLINTNEXTLINE(modernize-deprecated-headers): struct sigaction's header
#include <signal.h>
#include <sys/eventfd.h>
#include <sys/poll.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/statvfs.h>
#include <sys/types.h>
#include <sys/uio.h>
#include <sys/utsname.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <type_traits>
#include <utility>

#include "absl/base/nullability.h"
#include "bedrock/guarantee.h"
#include "bedrock/span_of.h"
#include "bedrock/syscalls_proof/libc_calls.h"

namespace bedrock {

constexpr uint32_t kMaxErrno = 4095;  // include/linux/err.h (Linux v6.18)

inline bool IsErrno(int number) {
  return number > 0 && std::cmp_less_equal(number, kMaxErrno);
}

// Where the C library has the errno of a thread, and what KeepCall is told of
// it.
int *absl_nonnull LibcErrnoLocation() __asm__("__errno_location");
inline std::array<Bytes, 1> ErrorNumber() {
  return {{{.first = LibcErrnoLocation(), .size = sizeof(int)}}};
}
inline int ErrorOf(int64_t answer) {
  return answer == -1 ? *LibcErrnoLocation() : 0;
}

// Reads a text up to its NUL, so that crux finds one that has none, or that its
// caller has not set. clang leaves out a loop of which nothing comes, but not a
// volatile read.
template <typename T>
bool IsReadAsText(T argument) {
  if constexpr (std::is_same_v<T, CText>) {
    const auto *text = static_cast<const unsigned char *>(argument.start);
    if (text == nullptr) return true;
    size_t size = 0;
    while (SpanOf(text, size + 1)[size] != 0) ++size;
    const volatile unsigned char &last = SpanOf(text, size + 1)[size];
    return last == 0;
  } else {
    return true;
  }
}

// It answers -1, and errno says why, or a number from 0 to `kMost`, and errno
// may then be any, as POSIX has it. It changes nothing else here.
template <typename Type, int64_t kMost>
struct AnswersUpTo;
template <typename Answer, typename... Arguments, int64_t kMost>
struct AnswersUpTo<Answer(Arguments...), kMost> {
  static bool Requires(Arguments... arguments) {
    return (IsReadAsText(arguments) && ...);
  }
  static std::array<Bytes, 1> Changes(Arguments... /*arguments*/) {
    return ErrorNumber();
  }
  static bool Allows(Arguments... /*arguments*/, Answer answer) {
    return (answer >= 0 && answer <= kMost) ||
           (answer == -1 && IsErrno(*LibcErrnoLocation()));
  }
};

// Adds `number` to the record of `call`, which has `kept` of them.
template <typename T>
void AddNumber(LibcCall &call, size_t &kept, T number) {
  call.arguments[kept] = AsNumber(number);
  ++kept;
}

// Adds an argument to the record of `call`: of a struct its numbers, and of
// another thing what AsKept says.
template <typename T>
void AddTo(LibcCall &call, size_t &kept, T argument) {
  if constexpr (std::is_same_v<T, const struct timespec *>) {
    AddNumber(call, kept, argument->tv_sec);
    AddNumber(call, kept, argument->tv_nsec);
  } else if constexpr (std::is_same_v<T, const struct rlimit *>) {
    AddNumber(call, kept, argument->rlim_cur);
    AddNumber(call, kept, argument->rlim_max);
  } else if constexpr (std::is_same_v<T, const struct mount_attr *>) {
    AddNumber(call, kept, argument->attr_set);
    AddNumber(call, kept, argument->attr_clr);
  } else if constexpr (std::is_same_v<T, const struct open_how *>) {
    AddNumber(call, kept, argument->flags);
    AddNumber(call, kept, argument->mode);
    AddNumber(call, kept, argument->resolve);
  } else {
    AddNumber(call, kept, AsKept(argument));
  }
}

// The same of one of `Libc`, of which a proof can ask how it was called.
template <typename Type, Libc kCall, int64_t kMost>
struct OfCall;
template <typename Answer, typename... Arguments, Libc kCall, int64_t kMost>
struct OfCall<Answer(Arguments...), kCall, kMost>
    : AnswersUpTo<Answer(Arguments...), kMost> {
  static void Keep(Arguments... arguments, Answer answer) {
    LibcCall call = {.function = kCall};
    size_t kept = 0;
    (AddTo(call, kept, arguments), ...);
    KeepCall(call, answer, ErrorOf(answer));
  }
};
template <typename Type, Libc kCall>
using AnswersZero = OfCall<Type, kCall, 0>;
template <typename Type, Libc kCall>
using AnswersInt = OfCall<Type, kCall, std::numeric_limits<int>::max()>;

// The bytes that a call fills: those at its `void *`, as many as the count
// after it says. Of one that reads them the pointer is to const.
template <typename... After>
std::span<char> RoomOf(void *absl_nullable first, size_t size,
                       After... /*after*/) {
  return SpanOf(static_cast<char *>(first), size);
}
template <typename... After>
std::span<const char> RoomOf(const void *absl_nullable first, size_t size,
                             After... /*after*/) {
  return SpanOf(static_cast<const char *>(first), size);
}
template <typename Before, typename... After>
auto RoomOf(Before /*before*/, After... after) {
  return RoomOf(after...);
}

// It answers a number of the bytes, which its caller gives it. Some say how
// many there would be if they are given no room (fs/xattr.c:do_getxattr, Linux
// v6.18).
template <typename Type, Libc kCall, bool kSaysSize>
struct Transfers;
template <typename Answer, typename... Arguments, Libc kCall, bool kSaysSize>
struct Transfers<Answer(Arguments...), kCall, kSaysSize>
    : OfCall<Answer(Arguments...), kCall, std::numeric_limits<Answer>::max()> {
  static bool Allows(Arguments... arguments, Answer answer) {
    size_t count = RoomOf(arguments...).size();
    bool is_up_to_count = answer == -1 || (kSaysSize && count == 0) ||
                          std::cmp_less_equal(answer, count);
    return is_up_to_count &&
           AnswersUpTo<Answer(Arguments...),
                       std::numeric_limits<Answer>::max()>::Allows(arguments...,
                                                                   answer);
  }
};
template <typename Type, Libc kCall>
struct ReadsRoom;
template <typename Answer, typename... Arguments, Libc kCall>
struct ReadsRoom<Answer(Arguments...), kCall>
    : Transfers<Answer(Arguments...), kCall, false> {
  static std::span<const char> Reads(Arguments... arguments) {
    return RoomOf(arguments...);
  }
};
// It answers 0 if it took all of them.
template <typename Type, Libc kCall>
struct TakesRoom;
template <typename Answer, typename... Arguments, Libc kCall>
struct TakesRoom<Answer(Arguments...), kCall>
    : AnswersZero<Answer(Arguments...), kCall> {
  static std::span<const char> Reads(Arguments... arguments) {
    return RoomOf(arguments...);
  }
};
// It may have changed also those after the ones that it has filled, and after
// an error any.
template <typename Type, Libc kCall, bool kSaysSize = false>
struct FillsRoom;
template <typename Answer, typename... Arguments, Libc kCall, bool kSaysSize>
struct FillsRoom<Answer(Arguments...), kCall, kSaysSize>
    : Transfers<Answer(Arguments...), kCall, kSaysSize> {
  static std::span<char> Fills(Arguments... arguments) {
    return RoomOf(arguments...);
  }
  static size_t Filled(Arguments... arguments, Answer answer) {
    size_t count = RoomOf(arguments...).size();
    return answer == -1 ? 0 : std::min(static_cast<size_t>(answer), count);
  }
};

// The kernel's sigset_t, which is the start of the C library's. sigemptyset(3)
// too sets no more of one (include/uapi/asm/signal.h, Linux v6.18; the code of
// glibc 2.41).
constexpr size_t kSignalBytes = sizeof(uint64_t);

// What is at a pointer to one thing that is not written, whose type says how
// much that is: no text, and no `const void *`.
template <typename T>
std::span<const char> BytesAt(T argument) {
  if constexpr (std::is_same_v<T, const sigset_t *>) {
    return SpanOf(reinterpret_cast<const char *>(argument), kSignalBytes);
  } else if constexpr (std::is_same_v<T, const struct file_handle *>) {
    return SpanOf(reinterpret_cast<const char *>(argument),
                  sizeof(*argument) + argument->handle_bytes);
  } else if constexpr (std::is_pointer_v<T> &&
                       !std::is_same_v<T, const void *>) {
    if (argument == nullptr) return {};
    return SpanOf(reinterpret_cast<const char *>(argument), sizeof(*argument));
  } else {
    return {};
  }
}
template <typename Type, Libc kCall, int64_t kMost = 0>
struct ReadsGiven;
template <typename Answer, typename... Arguments, Libc kCall, int64_t kMost>
struct ReadsGiven<Answer(Arguments...), kCall, kMost>
    : OfCall<Answer(Arguments...), kCall, kMost> {
  static std::array<std::span<const char>, sizeof...(Arguments)> Reads(
      Arguments... arguments) {
    return {BytesAt(arguments)...};
  }
};

// The rooms of a call with several. The kernel looks at none of them if there
// are fewer than 0 or more than UIO_MAXIOV (lib/iov_iter.c:iovec_from_user,
// Linux v6.18).
inline std::span<const struct iovec> PartsOf(
    int /*fd*/, const struct iovec *absl_nullable parts, int count,
    auto... /*after*/) {
  if (count < 0 || count > UIO_MAXIOV) return {};
  return SpanOf(parts, static_cast<size_t>(count));
}
inline std::span<char> RoomOfPart(const struct iovec &part) {
  return SpanOf(static_cast<char *>(part.iov_base), part.iov_len);
}

// Whether `rooms` have `size` bytes together, which may be more than a size_t.
bool HaveRoomFor(size_t size, std::ranges::range auto rooms) {
  for (std::span<char> room : rooms) {
    if (size <= room.size()) return true;
    size -= room.size();
  }
  return false;
}

// It answers a number of the bytes of all its rooms together.
template <typename Type, Libc kCall>
struct TransfersParts;
template <typename Answer, typename... Arguments, Libc kCall>
struct TransfersParts<Answer(Arguments...), kCall>
    : OfCall<Answer(Arguments...), kCall, std::numeric_limits<Answer>::max()> {
  static auto Rooms(Arguments... arguments) {
    return PartsOf(arguments...) | std::views::transform(RoomOfPart);
  }
  static bool Allows(Arguments... arguments, Answer answer) {
    return AnswersUpTo<Answer(Arguments...),
                       std::numeric_limits<Answer>::max()>::Allows(arguments...,
                                                                   answer) &&
           (answer <= 0 ||
            HaveRoomFor(static_cast<size_t>(answer), Rooms(arguments...)));
  }
};
template <typename Type, Libc kCall>
struct ReadsParts;
template <typename Answer, typename... Arguments, Libc kCall>
struct ReadsParts<Answer(Arguments...), kCall>
    : TransfersParts<Answer(Arguments...), kCall> {
  static auto Reads(Arguments... arguments) {
    return ReadsParts::Rooms(arguments...);
  }
};
template <typename Type, Libc kCall>
struct FillsParts;
template <typename Answer, typename... Arguments, Libc kCall>
struct FillsParts<Answer(Arguments...), kCall>
    : TransfersParts<Answer(Arguments...), kCall> {
  static auto Fills(Arguments... arguments) {
    return FillsParts::Rooms(arguments...);
  }
  static size_t Filled(Arguments... /*arguments*/, Answer answer) {
    return answer == -1 ? 0 : static_cast<size_t>(answer);
  }
};

// What a call fills, if the argument says where: one that is not const.
template <typename T>
std::span<char> OneOf(T *absl_nullable out) {
  if constexpr (std::is_const_v<T>) {
    return {};
  } else {
    return SpanOf(reinterpret_cast<char *>(out), sizeof(T));
  }
}
template <typename T>
std::span<char> OneOf(T /*argument*/) {
  return {};
}

// It answers 0 if it filled all of the one thing that it has room for. The
// record has the first number of it, and nothing of where it is.
template <typename Type, Libc kCall>
struct FillsOne;
template <typename Answer, typename... Arguments, Libc kCall>
struct FillsOne<Answer(Arguments...), kCall>
    : AnswersUpTo<Answer(Arguments...), 0> {
  static std::span<char> Fills(Arguments... arguments) {
    std::span<char> room;
    ((room = OneOf(arguments).empty() ? room : OneOf(arguments)), ...);
    return room;
  }
  static size_t Filled(Arguments... arguments, Answer answer) {
    return answer == 0 ? Fills(arguments...).size() : 0;
  }
  static void Keep(Arguments... arguments, Answer answer) {
    LibcCall call = {.function = kCall};
    size_t kept = 0;
    ((OneOf(arguments).empty() ? AddTo(call, kept, arguments) : void()), ...);
    KeepCall(call, answer, ErrorOf(answer));
    if (answer == 0) g_libc.filled = Load<uint64_t>(Fills(arguments...));
  }
};

// Those that are given no memory. Each has a name of ours, as some take any
// arguments in the C library's header, and a guarantee is of a function that
// does not (libc_rewrite.bzl).
// clang-format off
using OfDescriptor = int(int fd);
using OfNumber = int(int number);
using OfDescriptorAndNumber = int(int fd, int number);
OfDescriptor LibcClose __asm__("close");
OfDescriptor LibcFchdir __asm__("fchdir");
OfDescriptor LibcFdatasync __asm__("fdatasync");
OfDescriptor LibcFsync __asm__("fsync");
OfDescriptor LibcSyncfs __asm__("syncfs");
OfDescriptorAndNumber LibcInotifyRmWatch __asm__("inotify_rm_watch");
OfDescriptorAndNumber LibcSetns __asm__("setns");
OfNumber LibcInotifyInit1 __asm__("inotify_init1");
OfNumber LibcUnshare __asm__("unshare");
// clang-format on
int LibcEventfd(unsigned int value, int flags) __asm__("eventfd");
int LibcEventfdWrite(int fd, uint64_t value) __asm__("eventfd_write");
int LibcFallocate(int fd, int mode, off_t offset,
                  off_t length) __asm__("fallocate64");
int LibcFanotifyInit(unsigned int flags,
                     unsigned int event_f_flags) __asm__("fanotify_init");
int LibcFchmod(int fd, mode_t mode) __asm__("fchmod");
int LibcFcntl(int fd, int command, int argument) __asm__("proof_fcntl");
int LibcFsmount(int fd, unsigned int flags,
                unsigned int attributes) __asm__("fsmount");
int LibcFtruncate(int fd, off_t length) __asm__("ftruncate64");
int LibcIoctl(int fd, uint64_t request) __asm__("proof_ioctl");
off_t LibcLseek(int fd, off_t offset, int whence) __asm__("lseek64");
int64_t LibcPidfdGetfd(int fd, int target,
                       unsigned int flags) __asm__("proof_pidfd_getfd");
int64_t LibcPidfdOpen(pid_t pid,
                      unsigned int flags) __asm__("proof_pidfd_open");
int LibcPosixFadvise(int fd, off_t offset, off_t length,
                     int advice) __asm__("posix_fadvise64");
int LibcPrctl(int option, uint64_t argument, uint64_t third, uint64_t fourth,
              uint64_t fifth) __asm__("proof_prctl");
int LibcSetresgid(gid_t real, gid_t effective,
                  gid_t saved) __asm__("setresgid");
int64_t LibcSetresgidOfThread(gid_t real, gid_t effective,
                              gid_t saved) __asm__("proof_setresgid");
int LibcSetresuid(uid_t real, uid_t effective,
                  uid_t saved) __asm__("setresuid");
int64_t LibcSetresuidOfThread(uid_t real, uid_t effective,
                              uid_t saved) __asm__("proof_setresuid");
pid_t LibcSetsid() __asm__("setsid");
int LibcSyncFileRange(int fd, int64_t offset, int64_t bytes,
                      unsigned int flags) __asm__("sync_file_range");

// Those that fill memory, or read it. Of a text the record has what it says.
ssize_t LibcFgetxattr(int fd, CText name, void *absl_nullable value,
                      size_t count) __asm__("fgetxattr");
ssize_t LibcFlistxattr(int fd, void *absl_nullable list,
                       size_t count) __asm__("flistxattr");
int64_t LibcGetdents64(int fd, void *absl_nullable buffer,
                       size_t count) __asm__("proof_getdents64");
int LibcFsetxattr(int fd, CText name, const void *absl_nullable value,
                  size_t count, int flags) __asm__("fsetxattr");
ssize_t LibcGetxattr(CText path, CText name, void *absl_nullable value,
                     size_t count) __asm__("getxattr");
ssize_t LibcListxattr(CText path, void *absl_nullable list,
                      size_t count) __asm__("listxattr");
ssize_t LibcPread(int fd, void *absl_nullable buffer, size_t count,
                  off_t offset) __asm__("pread64");
ssize_t LibcPwrite(int fd, const void *absl_nullable buffer, size_t count,
                   off_t offset) __asm__("pwrite64");
ssize_t LibcRead(int fd, void *absl_nullable buffer,
                 size_t count) __asm__("read");
ssize_t LibcReadlinkat(int fd, CText path, void *absl_nullable buffer,
                       size_t count) __asm__("readlinkat");
ssize_t LibcSend(int fd, const void *absl_nullable buffer, size_t count,
                 int flags) __asm__("send");
int LibcSetxattr(CText path, CText name, const void *absl_nullable value,
                 size_t count, int flags) __asm__("setxattr");
ssize_t LibcWrite(int fd, const void *absl_nullable buffer,
                  size_t count) __asm__("write");

// Those that read texts and no other memory.
int LibcChdir(CText path) __asm__("chdir");
int LibcChmod(CText path, mode_t mode) __asm__("chmod");
int LibcChroot(CText path) __asm__("chroot");
int LibcFaccessat(int fd, CText path, int mode, int flags) __asm__("faccessat");
int LibcFanotifyMark(int fd, unsigned int flags, uint64_t mask, int dirfd,
                     CText path) __asm__("fanotify_mark");
int LibcFchmodat(int fd, CText path, mode_t mode,
                 int flags) __asm__("fchmodat");
int64_t LibcFchmodat2(int fd, CText path, mode_t mode,
                      int flags) __asm__("proof_fchmodat2");
int LibcFchownat(int fd, CText path, uid_t owner, gid_t group,
                 int flags) __asm__("fchownat");
int LibcFremovexattr(int fd, CText name) __asm__("fremovexattr");
int LibcFsconfig(int fd, unsigned int command, CText key, CText value,
                 int aux) __asm__("fsconfig");
int LibcFsopen(CText name, unsigned int flags) __asm__("fsopen");
int LibcFspick(int fd, CText path, unsigned int flags) __asm__("fspick");
int LibcInotifyAddWatch(int fd, CText path,
                        uint32_t mask) __asm__("inotify_add_watch");
int LibcLinkat(int from_fd, CText from, int to_fd, CText to,
               int flags) __asm__("linkat");
int LibcMkdir(CText path, mode_t mode) __asm__("mkdir");
int LibcMkdirat(int fd, CText path, mode_t mode) __asm__("mkdirat");
int LibcMknodat(int fd, CText path, mode_t mode,
                dev_t device) __asm__("mknodat");
int LibcMoveMount(int from_fd, CText from, int to_fd, CText to,
                  unsigned int flags) __asm__("move_mount");
int LibcOpen(CText path, int flags, mode_t mode) __asm__("proof_open");
int LibcOpenTree(int fd, CText path, unsigned int flags) __asm__("open_tree");
int LibcOpenat(int fd, CText path, int flags,
               mode_t mode) __asm__("proof_openat");
int LibcRemovexattr(CText path, CText name) __asm__("removexattr");
int LibcRename(CText from, CText to) __asm__("rename");
int LibcRenameat2(int from_fd, CText from, int to_fd, CText to,
                  unsigned int flags) __asm__("renameat2");
int LibcRmdir(CText path) __asm__("rmdir");
int LibcSymlink(CText target, CText path) __asm__("symlink");
int LibcSymlinkat(CText target, int fd, CText path) __asm__("symlinkat");
int LibcTruncate(CText path, off_t length) __asm__("truncate64");
int LibcUmount2(CText path, int flags) __asm__("umount2");
int LibcUnlink(CText path) __asm__("unlink");
int LibcUnlinkat(int fd, CText path, int flags) __asm__("unlinkat");

// Those that fill several rooms, or read them.
ssize_t LibcPreadv(int fd, const struct iovec *absl_nullable parts, int count,
                   off_t offset) __asm__("preadv64");
ssize_t LibcPreadv2(int fd, const struct iovec *absl_nullable parts, int count,
                    off_t offset, int flags) __asm__("preadv64v2");
ssize_t LibcPwritev(int fd, const struct iovec *absl_nullable parts, int count,
                    off_t offset) __asm__("pwritev64");
ssize_t LibcPwritev2(int fd, const struct iovec *absl_nullable parts, int count,
                     off_t offset, int flags) __asm__("pwritev64v2");
ssize_t LibcReadv(int fd, const struct iovec *absl_nullable parts,
                  int count) __asm__("readv");
ssize_t LibcWritev(int fd, const struct iovec *absl_nullable parts,
                   int count) __asm__("writev");

// Those that read a struct.
using TwoTimes = struct timespec[2];
int LibcFutimens(int fd,
                 const TwoTimes *absl_nullable times) __asm__("futimens");
int LibcUtimensat(int fd, CText path, const TwoTimes *absl_nullable times,
                  int flags) __asm__("utimensat");
int LibcNanosleep(const struct timespec *absl_nonnull time,
                  const void *absl_nullable rest) __asm__("nanosleep");
int LibcSetrlimit(
    int resource,
    const struct rlimit *absl_nonnull limit) __asm__("setrlimit64");
int LibcMountSetattr(int fd, CText path, unsigned int flags,
                     const struct mount_attr *absl_nonnull attributes,
                     size_t size) __asm__("mount_setattr");
int64_t LibcOpenat2(int fd, CText path, const struct open_how *absl_nonnull how,
                    size_t size) __asm__("proof_openat2");
int LibcSignalfd(int fd, const uint64_t *absl_nonnull mask,
                 int flags) __asm__("signalfd");
int LibcOpenByHandleAt(int fd, const struct file_handle *absl_nonnull handle,
                       int flags) __asm__("open_by_handle_at");
int64_t LibcPidfdSendSignal(
    int fd, int signal, const void *absl_nullable info,
    unsigned int flags) __asm__("proof_pidfd_send_signal");
// What is at `data` is a matter of the filesystem, so that nothing is asked of
// it.
int LibcMount(CText source, CText target, CText type, uint64_t flags,
              const void *absl_nullable data) __asm__("mount");

// Those that change what they read.
ssize_t LibcCopyFileRange(int from, off_t *absl_nonnull at, int to,
                          off_t *absl_nonnull to_at, size_t count,
                          unsigned int flags) __asm__("copy_file_range");
int LibcFcntlLock(int fd, int command,
                  struct flock *absl_nonnull lock) __asm__("proof_fcntl_lock");

// ioctl(2) with an argument that is a pointer.
int LibcIoctlAt(int fd, uint64_t request,
                void *absl_nonnull at) __asm__("proof_ioctl_at");

int LibcNameToHandleAt(int fd, CText path,
                       struct file_handle *absl_nonnull handle,
                       int *absl_nonnull mount,
                       int flags) __asm__("name_to_handle_at");
int LibcPoll(struct pollfd *absl_nullable polled, nfds_t count,
             int timeout) __asm__("poll");
int LibcPthreadSigmask(int how, const sigset_t *absl_nonnull set,
                       sigset_t *absl_nullable old) __asm__("pthread_sigmask");
int LibcSigaction(int signal, const struct sigaction *absl_nullable action,
                  struct sigaction *absl_nullable old) __asm__("sigaction");
int LibcSigemptyset(sigset_t *absl_nonnull set) __asm__("sigemptyset");
int LibcSocketpair(int domain, int type, int protocol,
                   int *absl_nonnull pair) __asm__("socketpair");

// Those that fill one struct or number.
int LibcClockGettime(int clock, struct timespec *absl_nonnull out) __asm__(
    "clock_gettime");
int LibcEventfdRead(int fd,
                    eventfd_t *absl_nonnull out) __asm__("eventfd_read");
int LibcFstat(int fd, struct stat *absl_nonnull out) __asm__("fstat64");
int LibcFstatat(int fd, CText path, struct stat *absl_nonnull out,
                int flags) __asm__("fstatat64");
int LibcFstatfs(int fd, struct statfs *absl_nonnull out) __asm__("fstatfs64");
int LibcFstatvfs(int fd,
                 struct statvfs *absl_nonnull out) __asm__("fstatvfs64");
int LibcGetrlimit(int resource,
                  struct rlimit *absl_nonnull out) __asm__("getrlimit64");
int LibcStat(CText path, struct stat *absl_nonnull out) __asm__("stat64");
int LibcStatfs(CText path, struct statfs *absl_nonnull out) __asm__("statfs64");
int LibcStatx(int fd, CText path, int flags, unsigned int mask,
              struct statx *absl_nonnull out) __asm__("statx");
int LibcUname(struct utsname *absl_nonnull out) __asm__("uname");

// It is none of `Libc`: a wrapper of another call may close what it got.
template <>
struct Guarantee<&LibcClose> : AnswersUpTo<OfDescriptor, 0> {
  static void Keep(int fd, int answer) { KeepClose(fd, ErrorOf(answer)); }
};
template <>
struct Guarantee<&LibcEventfdWrite>
    : AnswersZero<decltype(LibcEventfdWrite), Libc::kEventfdWrite> {};
template <>
struct Guarantee<&LibcFallocate>
    : AnswersZero<decltype(LibcFallocate), Libc::kFallocate> {};
template <>
struct Guarantee<&LibcFchdir>
    : AnswersZero<decltype(LibcFchdir), Libc::kFchdir> {};
template <>
struct Guarantee<&LibcFchmod>
    : AnswersZero<decltype(LibcFchmod), Libc::kFchmod> {};
template <>
struct Guarantee<&LibcFdatasync>
    : AnswersZero<decltype(LibcFdatasync), Libc::kFdatasync> {};
template <>
struct Guarantee<&LibcFsync> : AnswersZero<decltype(LibcFsync), Libc::kFsync> {
};
template <>
struct Guarantee<&LibcFtruncate>
    : AnswersZero<decltype(LibcFtruncate), Libc::kFtruncate> {};
template <>
struct Guarantee<&LibcInotifyRmWatch>
    : AnswersZero<decltype(LibcInotifyRmWatch), Libc::kInotifyRmWatch> {};
// Others answer a number, or write where an argument points
// (kernel/sys.c:prctl, Linux v6.18).
template <>
struct Guarantee<&LibcPrctl> : AnswersZero<decltype(LibcPrctl), Libc::kPrctl> {
  static bool Requires(int option, uint64_t /*argument*/, uint64_t /*third*/,
                       uint64_t /*fourth*/, uint64_t /*fifth*/) {
    return option == PR_CAPBSET_DROP || option == PR_SET_PDEATHSIG;
  }
};
template <>
struct Guarantee<&LibcSetns> : AnswersZero<decltype(LibcSetns), Libc::kSetns> {
};
template <>
struct Guarantee<&LibcSetresgid>
    : AnswersZero<decltype(LibcSetresgid), Libc::kSetresgid> {};
template <>
struct Guarantee<&LibcSetresgidOfThread>
    : AnswersZero<decltype(LibcSetresgidOfThread), Libc::kSetresgidOfThread> {};
template <>
struct Guarantee<&LibcSetresuid>
    : AnswersZero<decltype(LibcSetresuid), Libc::kSetresuid> {};
template <>
struct Guarantee<&LibcSetresuidOfThread>
    : AnswersZero<decltype(LibcSetresuidOfThread), Libc::kSetresuidOfThread> {};
template <>
struct Guarantee<&LibcSyncFileRange>
    : AnswersZero<decltype(LibcSyncFileRange), Libc::kSyncFileRange> {};
template <>
struct Guarantee<&LibcSyncfs>
    : AnswersZero<decltype(LibcSyncfs), Libc::kSyncfs> {};
template <>
struct Guarantee<&LibcUnshare>
    : AnswersZero<decltype(LibcUnshare), Libc::kUnshare> {};
template <>
struct Guarantee<&LibcEventfd>
    : AnswersInt<decltype(LibcEventfd), Libc::kEventfd> {};
template <>
struct Guarantee<&LibcFanotifyInit>
    : AnswersInt<decltype(LibcFanotifyInit), Libc::kFanotifyInit> {};
// Others take a pointer, or answer less than 0 and no error, as F_GETOWN does
// for a group of processes (fs/fcntl.c:do_fcntl, Linux v6.18).
template <>
struct Guarantee<&LibcFcntl> : AnswersInt<decltype(LibcFcntl), Libc::kFcntl> {
  static bool Requires(int /*fd*/, int command, int /*argument*/) {
    return command == F_DUPFD_CLOEXEC || command == F_GETFD ||
           command == F_GETFL || command == F_SETFL || command == F_SETLEASE ||
           command == F_SETSIG || command == F_NOTIFY;
  }
};
template <>
struct Guarantee<&LibcFsmount>
    : AnswersInt<decltype(LibcFsmount), Libc::kFsmount> {};
template <>
struct Guarantee<&LibcInotifyInit1>
    : AnswersInt<decltype(LibcInotifyInit1), Libc::kInotifyInit1> {};
// These look at no argument. Another would take what its register has
// (fs/btrfs/ioctl.c:btrfs_ioctl, drivers/block/loop.c:loop_control_ioctl,
// fs/nsfs.c:ns_ioctl, drivers/char/random.c:random_ioctl, Linux v7.3-rc7).
template <>
struct Guarantee<&LibcIoctl> : AnswersInt<decltype(LibcIoctl), Libc::kIoctl> {
  static bool Requires(int /*fd*/, uint64_t request) {
    return request == BTRFS_IOC_SYNC || request == LOOP_CTL_GET_FREE ||
           request == NS_GET_PARENT || request == RNDRESEEDCRNG;
  }
};
template <>
struct Guarantee<&LibcPidfdGetfd>
    : AnswersInt<decltype(LibcPidfdGetfd), Libc::kPidfdGetfd> {};
template <>
struct Guarantee<&LibcPidfdOpen>
    : AnswersInt<decltype(LibcPidfdOpen), Libc::kPidfdOpen> {};
template <>
struct Guarantee<&LibcSetsid>
    : AnswersInt<decltype(LibcSetsid), Libc::kSetsid> {};
template <>
struct Guarantee<&LibcLseek> : OfCall<decltype(LibcLseek), Libc::kLseek,
                                      std::numeric_limits<off_t>::max()> {};

template <>
struct Guarantee<&LibcFgetxattr>
    : FillsRoom<decltype(LibcFgetxattr), Libc::kFgetxattr, true> {};
template <>
struct Guarantee<&LibcFlistxattr>
    : FillsRoom<decltype(LibcFlistxattr), Libc::kFlistxattr, true> {};
// It leaves out the bytes between a name and the next record, so that some of
// the first `answer` are not set (fs/readdir.c:filldir64, Linux v6.18). Which
// ones is not said here, so that a caller has to set all of them before.
template <>
struct Guarantee<&LibcGetdents64>
    : FillsRoom<decltype(LibcGetdents64), Libc::kGetdents64> {
  static size_t Filled(int /*fd*/, void *absl_nullable /*buffer*/,
                       size_t /*count*/, int64_t /*answer*/) {
    return 0;
  }
};
template <>
struct Guarantee<&LibcGetxattr>
    : FillsRoom<decltype(LibcGetxattr), Libc::kGetxattr, true> {};
template <>
struct Guarantee<&LibcListxattr>
    : FillsRoom<decltype(LibcListxattr), Libc::kListxattr, true> {};
template <>
struct Guarantee<&LibcPread> : FillsRoom<decltype(LibcPread), Libc::kPread> {};
template <>
struct Guarantee<&LibcReadlinkat>
    : FillsRoom<decltype(LibcReadlinkat), Libc::kReadlinkat> {};
template <>
struct Guarantee<&LibcPwrite> : ReadsRoom<decltype(LibcPwrite), Libc::kPwrite> {
};
template <>
struct Guarantee<&LibcSend> : ReadsRoom<decltype(LibcSend), Libc::kSend> {};
template <>
struct Guarantee<&LibcFsetxattr>
    : TakesRoom<decltype(LibcFsetxattr), Libc::kFsetxattr> {};
template <>
struct Guarantee<&LibcSetxattr>
    : TakesRoom<decltype(LibcSetxattr), Libc::kSetxattr> {};
template <>
struct Guarantee<&LibcWrite> : ReadsRoom<decltype(LibcWrite), Libc::kWrite> {};
// Where a proof asks for it, the record has the first number that came.
template <>
struct Guarantee<&LibcRead> : FillsRoom<decltype(LibcRead), Libc::kRead> {
  static void Keep(int fd, void *absl_nullable buffer, size_t count,
                   ssize_t answer) {
    FillsRoom<decltype(LibcRead), Libc::kRead>::Keep(fd, buffer, count, answer);
    if (g_libc.reads && answer >= ssize_t{sizeof(uint32_t)}) {
      g_libc.filled =
          Load<uint32_t>(SpanOf(static_cast<char *>(buffer), count));
    }
  }
};

template <>
struct Guarantee<&LibcChdir> : AnswersZero<decltype(LibcChdir), Libc::kChdir> {
};
template <>
struct Guarantee<&LibcChmod> : AnswersZero<decltype(LibcChmod), Libc::kChmod> {
};
template <>
struct Guarantee<&LibcChroot>
    : AnswersZero<decltype(LibcChroot), Libc::kChroot> {};
template <>
struct Guarantee<&LibcFaccessat>
    : AnswersZero<decltype(LibcFaccessat), Libc::kFaccessat> {};
template <>
struct Guarantee<&LibcFanotifyMark>
    : AnswersZero<decltype(LibcFanotifyMark), Libc::kFanotifyMark> {};
template <>
struct Guarantee<&LibcFchmodat>
    : AnswersZero<decltype(LibcFchmodat), Libc::kFchmodat> {};
template <>
struct Guarantee<&LibcFchmodat2>
    : AnswersZero<decltype(LibcFchmodat2), Libc::kFchmodat2> {};
template <>
struct Guarantee<&LibcFchownat>
    : AnswersZero<decltype(LibcFchownat), Libc::kFchownat> {};
template <>
struct Guarantee<&LibcFremovexattr>
    : AnswersZero<decltype(LibcFremovexattr), Libc::kFremovexattr> {};
template <>
struct Guarantee<&LibcFsconfig>
    : AnswersZero<decltype(LibcFsconfig), Libc::kFsconfig> {};
template <>
struct Guarantee<&LibcFsopen>
    : AnswersInt<decltype(LibcFsopen), Libc::kFsopen> {};
template <>
struct Guarantee<&LibcFspick>
    : AnswersInt<decltype(LibcFspick), Libc::kFspick> {};
template <>
struct Guarantee<&LibcInotifyAddWatch>
    : AnswersInt<decltype(LibcInotifyAddWatch), Libc::kInotifyAddWatch> {};
template <>
struct Guarantee<&LibcLinkat>
    : AnswersZero<decltype(LibcLinkat), Libc::kLinkat> {};
template <>
struct Guarantee<&LibcMkdir> : AnswersZero<decltype(LibcMkdir), Libc::kMkdir> {
};
template <>
struct Guarantee<&LibcMkdirat>
    : AnswersZero<decltype(LibcMkdirat), Libc::kMkdirat> {};
template <>
struct Guarantee<&LibcMknodat>
    : AnswersZero<decltype(LibcMknodat), Libc::kMknodat> {};
template <>
struct Guarantee<&LibcMoveMount>
    : AnswersZero<decltype(LibcMoveMount), Libc::kMoveMount> {};
template <>
struct Guarantee<&LibcOpen> : AnswersInt<decltype(LibcOpen), Libc::kOpen> {};
template <>
struct Guarantee<&LibcOpenTree>
    : AnswersInt<decltype(LibcOpenTree), Libc::kOpenTree> {};
template <>
struct Guarantee<&LibcOpenat>
    : AnswersInt<decltype(LibcOpenat), Libc::kOpenat> {};
template <>
struct Guarantee<&LibcRemovexattr>
    : AnswersZero<decltype(LibcRemovexattr), Libc::kRemovexattr> {};
template <>
struct Guarantee<&LibcRename>
    : AnswersZero<decltype(LibcRename), Libc::kRename> {};
template <>
struct Guarantee<&LibcRenameat2>
    : AnswersZero<decltype(LibcRenameat2), Libc::kRenameat2> {};
template <>
struct Guarantee<&LibcRmdir> : AnswersZero<decltype(LibcRmdir), Libc::kRmdir> {
};
template <>
struct Guarantee<&LibcSymlink>
    : AnswersZero<decltype(LibcSymlink), Libc::kSymlink> {};
template <>
struct Guarantee<&LibcSymlinkat>
    : AnswersZero<decltype(LibcSymlinkat), Libc::kSymlinkat> {};
template <>
struct Guarantee<&LibcTruncate>
    : AnswersZero<decltype(LibcTruncate), Libc::kTruncate> {};
template <>
struct Guarantee<&LibcUmount2>
    : AnswersZero<decltype(LibcUmount2), Libc::kUmount2> {};
template <>
struct Guarantee<&LibcUnlink>
    : AnswersZero<decltype(LibcUnlink), Libc::kUnlink> {};
template <>
struct Guarantee<&LibcUnlinkat>
    : AnswersZero<decltype(LibcUnlinkat), Libc::kUnlinkat> {};

template <>
struct Guarantee<&LibcClockGettime>
    : FillsOne<decltype(LibcClockGettime), Libc::kClockGettime> {};
template <>
struct Guarantee<&LibcEventfdRead>
    : FillsOne<decltype(LibcEventfdRead), Libc::kEventfdRead> {};
template <>
struct Guarantee<&LibcFstat> : FillsOne<decltype(LibcFstat), Libc::kFstat> {};
template <>
struct Guarantee<&LibcFstatat>
    : FillsOne<decltype(LibcFstatat), Libc::kFstatat> {};
template <>
struct Guarantee<&LibcFstatfs>
    : FillsOne<decltype(LibcFstatfs), Libc::kFstatfs> {};
template <>
struct Guarantee<&LibcFstatvfs>
    : FillsOne<decltype(LibcFstatvfs), Libc::kFstatvfs> {};
template <>
struct Guarantee<&LibcGetrlimit>
    : FillsOne<decltype(LibcGetrlimit), Libc::kGetrlimit> {};
template <>
struct Guarantee<&LibcStat> : FillsOne<decltype(LibcStat), Libc::kStat> {};
template <>
struct Guarantee<&LibcStatfs> : FillsOne<decltype(LibcStatfs), Libc::kStatfs> {
};
template <>
struct Guarantee<&LibcStatx> : FillsOne<decltype(LibcStatx), Libc::kStatx> {};
template <>
struct Guarantee<&LibcUname> : FillsOne<decltype(LibcUname), Libc::kUname> {};

template <>
struct Guarantee<&LibcPreadv2>
    : FillsParts<decltype(LibcPreadv2), Libc::kPreadv2> {};
template <>
struct Guarantee<&LibcPreadv>
    : FillsParts<decltype(LibcPreadv), Libc::kPreadv> {};
template <>
struct Guarantee<&LibcPwritev2>
    : ReadsParts<decltype(LibcPwritev2), Libc::kPwritev2> {};
template <>
struct Guarantee<&LibcPwritev>
    : ReadsParts<decltype(LibcPwritev), Libc::kPwritev> {};
template <>
struct Guarantee<&LibcReadv> : FillsParts<decltype(LibcReadv), Libc::kReadv> {};
template <>
struct Guarantee<&LibcWritev>
    : ReadsParts<decltype(LibcWritev), Libc::kWritev> {};

template <>
struct Guarantee<&LibcFutimens>
    : ReadsGiven<decltype(LibcFutimens), Libc::kFutimens> {};
template <>
struct Guarantee<&LibcMount> : AnswersZero<decltype(LibcMount), Libc::kMount> {
};
template <>
struct Guarantee<&LibcMountSetattr>
    : ReadsGiven<decltype(LibcMountSetattr), Libc::kMountSetattr> {
  // It reads as many as it is told (fs/namespace.c:wants_mount_setattr, v6.18).
  static bool Requires(int /*fd*/, CText /*path*/, unsigned int /*flags*/,
                       const struct mount_attr *absl_nonnull attributes,
                       size_t size) {
    return size == sizeof(*attributes);
  }
};
template <>
struct Guarantee<&LibcNanosleep>
    : ReadsGiven<decltype(LibcNanosleep), Libc::kNanosleep> {
  // It writes the time that is left to another `rest`, which is not said here.
  static bool Requires(const struct timespec *absl_nonnull /*time*/,
                       const void *absl_nullable rest) {
    return rest == nullptr;
  }
};
template <>
struct Guarantee<&LibcOpenByHandleAt>
    : ReadsGiven<decltype(LibcOpenByHandleAt), Libc::kOpenByHandleAt,
                 std::numeric_limits<int>::max()> {};
template <>
struct Guarantee<&LibcOpenat2>
    : ReadsGiven<decltype(LibcOpenat2), Libc::kOpenat2,
                 std::numeric_limits<int>::max()> {
  // It reads as many as it is told (fs/open.c:openat2, v6.18).
  static bool Requires(int /*fd*/, CText /*path*/,
                       const struct open_how *absl_nonnull how, size_t size) {
    return size == sizeof(*how);
  }
};
template <>
struct Guarantee<&LibcPidfdSendSignal>
    : AnswersZero<decltype(LibcPidfdSendSignal), Libc::kPidfdSendSignal> {
  // It reads another `info`, which is not said here.
  static bool Requires(int /*fd*/, int /*signal*/,
                       const void *absl_nullable info, unsigned int /*flags*/) {
    return info == nullptr;
  }
};
template <>
struct Guarantee<&LibcSetrlimit>
    : ReadsGiven<decltype(LibcSetrlimit), Libc::kSetrlimit> {};
template <>
struct Guarantee<&LibcSignalfd>
    : ReadsGiven<decltype(LibcSignalfd), Libc::kSignalfd,
                 std::numeric_limits<int>::max()> {};
template <>
struct Guarantee<&LibcUtimensat>
    : ReadsGiven<decltype(LibcUtimensat), Libc::kUtimensat> {};

// What the kernel does with the memory that an ioctl(2) gets.
struct IoctlMemory {
  size_t read = 0;    // of its first bytes, at most
  size_t filled = 0;  // may be changed
  size_t set = 0;     // of the first of these, after an answer that is no error
};
// The number of a request says how many bytes may be read and written, and not
// that they are, or what is done at a pointer in them. A proof that makes one
// that is not here fails until somebody has said it, and what shows that.
inline std::optional<IoctlMemory> MemoryOf(uint64_t request) {
  // ext4, xfs and btrfs write an int, where the number says a long. What a FUSE
  // server answers can be all of that (fs/fuse/ioctl.c:fuse_do_ioctl, v6.18),
  // and less than an int, which is not said here.
  if (request == FS_IOC_GETVERSION) {
    return IoctlMemory{
        .read = 0, .filled = sizeof(int64_t), .set = sizeof(int)};
  }
  // btrfs writes the label without a NUL, and nothing if there is none
  // (fs/btrfs/ioctl.c:btrfs_ioctl_get_fslabel, v6.18). What a FUSE server
  // answers can be all of it, and without a NUL too.
  if (request == FS_IOC_GETFSLABEL) {
    return IoctlMemory{.read = 0, .filled = FSLABEL_MAX, .set = 0};
  }
  // The VFS writes and reads an int (fs/file_attr.c:ioctl_getflags, v6.18).
  if (request == FS_IOC_GETFLAGS) {
    return IoctlMemory{.read = 0, .filled = sizeof(int), .set = sizeof(int)};
  }
  if (request == FS_IOC_SETFLAGS) {
    return IoctlMemory{.read = sizeof(int), .filled = 0, .set = 0};
  }
  return std::nullopt;
}
template <>
struct Guarantee<&LibcIoctlAt>
    : AnswersUpTo<decltype(LibcIoctlAt), std::numeric_limits<int>::max()> {
  static bool Requires(int /*fd*/, uint64_t request,
                       void *absl_nonnull /*at*/) {
    return MemoryOf(request).has_value();
  }
  static std::span<const char> Reads(int /*fd*/, uint64_t request,
                                     void *absl_nonnull at) {
    return SpanOf(static_cast<const char *>(at),
                  MemoryOf(request).value_or(IoctlMemory()).read);
  }
  static std::span<char> Fills(int /*fd*/, uint64_t request,
                               void *absl_nonnull at) {
    return SpanOf(static_cast<char *>(at),
                  MemoryOf(request).value_or(IoctlMemory()).filled);
  }
  static size_t Filled(int /*fd*/, uint64_t request, void *absl_nonnull /*at*/,
                       int answer) {
    return answer == -1 ? 0 : MemoryOf(request).value_or(IoctlMemory()).set;
  }
  static void Keep(int fd, uint64_t request, void *absl_nonnull at,
                   int answer) {
    KeepCall(CallOf(Libc::kIoctl, fd, request), answer, ErrorOf(answer));
    std::span<char> set =
        Fills(fd, request, at).first(Filled(fd, request, at, answer));
    if (set.size() >= sizeof(uint32_t)) g_libc.filled = Load<uint32_t>(set);
  }
};

// It moves both offsets by what it answers, which is not said here.
template <>
struct Guarantee<&LibcCopyFileRange>
    : AnswersUpTo<decltype(LibcCopyFileRange),
                  std::numeric_limits<ssize_t>::max()> {
  using Offsets = std::array<off_t, 2>;
  static std::array<std::span<char>, 2> Reads(int from, off_t *absl_nonnull at,
                                              int to, off_t *absl_nonnull to_at,
                                              size_t count,
                                              unsigned int flags) {
    return Fills(from, at, to, to_at, count, flags);
  }
  static std::array<std::span<char>, 2> Fills(
      int /*from*/, off_t *absl_nonnull at, int /*to*/,
      off_t *absl_nonnull to_at, size_t /*count*/, unsigned int /*flags*/) {
    return {OneOf(at), OneOf(to_at)};
  }
  static size_t Filled(int /*from*/, off_t *absl_nonnull /*at*/, int /*to*/,
                       off_t *absl_nonnull /*to_at*/, size_t /*count*/,
                       unsigned int /*flags*/, ssize_t answer) {
    return answer == -1 ? 0 : sizeof(Offsets);
  }
  static Offsets Before(int /*from*/, const off_t *absl_nonnull at, int /*to*/,
                        const off_t *absl_nonnull to_at, size_t /*count*/,
                        unsigned int /*flags*/) {
    return {*at, *to_at};
  }
  static bool Allows(int from, off_t *absl_nonnull at, int to,
                     off_t *absl_nonnull to_at, size_t count,
                     unsigned int flags, ssize_t answer,
                     const Offsets & /*was*/) {
    return AnswersUpTo::Allows(from, at, to, to_at, count, flags, answer) &&
           (answer == -1 || std::cmp_less_equal(answer, count));
  }
  static void Keep(int from, off_t *absl_nonnull /*at*/, int to,
                   off_t *absl_nonnull /*to_at*/, size_t count,
                   unsigned int flags, ssize_t answer, const Offsets &was) {
    KeepCall(
        CallOf(Libc::kCopyFileRange, from, was[0], to, was[1], count, flags),
        answer, ErrorOf(answer));
  }
};
// A command that asks for a lock fills its numbers, and no other does. The
// bytes between them come back as they were (fs/locks.c:fcntl_getlk and
// posix_lock_to_flock, Linux v6.18).
template <>
struct Guarantee<&LibcFcntlLock> : AnswersUpTo<decltype(LibcFcntlLock), 0> {
  static bool Requires(int /*fd*/, int command,
                       struct flock *absl_nonnull /*lock*/) {
    return IsAsked(command) || command == F_SETLK || command == F_SETLKW ||
           command == F_OFD_SETLK || command == F_OFD_SETLKW;
  }
  static bool IsAsked(int command) {
    return command == F_GETLK || command == F_OFD_GETLK;
  }
  // Nobody has set the bytes between its numbers.
  static std::array<std::span<char>, 2> Reads(int /*fd*/, int /*command*/,
                                              struct flock *absl_nonnull lock) {
    constexpr size_t kPidEnd =
        offsetof(struct flock, l_pid) + sizeof(lock->l_pid);
    constexpr size_t kStart = offsetof(struct flock, l_start);
    std::span<char> bytes = OneOf(lock);
    return {
        bytes.first(offsetof(struct flock, l_whence) + sizeof(lock->l_whence)),
        bytes.subspan(kStart, kPidEnd - kStart)};
  }
  static std::array<std::span<char>, 2> Fills(int fd, int command,
                                              struct flock *absl_nonnull lock) {
    if (!IsAsked(command)) return {};
    return Reads(fd, command, lock);
  }
  static size_t Filled(int fd, int command, struct flock *absl_nonnull lock,
                       int answer) {
    auto [kind, range] = Fills(fd, command, lock);
    return answer == -1 ? 0 : kind.size() + range.size();
  }
  // Its numbers and no copy of it, which would read also what nobody has set.
  static LibcCall Before(int fd, int command, struct flock *absl_nonnull lock) {
    return LockCallOf(fd, command, *lock);
  }
  static bool Allows(int fd, int command, struct flock *absl_nonnull lock,
                     int answer, const LibcCall & /*was*/) {
    return AnswersUpTo::Allows(fd, command, lock, answer);
  }
  static void Keep(int /*fd*/, int command, struct flock *absl_nonnull lock,
                   int answer, const LibcCall &was) {
    KeepCall(was, answer, ErrorOf(answer));
    if (answer == 0 && IsAsked(command)) {
      g_libc.filled = static_cast<uint64_t>(lock->l_start);
    }
  }
};

// It answers the error itself, and errno says nothing of it.
template <>
struct Guarantee<&LibcPosixFadvise> {
  static std::array<Bytes, 1> Changes(int /*fd*/, off_t /*offset*/,
                                      off_t /*length*/, int /*advice*/) {
    return ErrorNumber();
  }
  static bool Allows(int /*fd*/, off_t /*offset*/, off_t /*length*/,
                     int /*advice*/, int answer) {
    return answer == 0 || IsErrno(answer);
  }
  static void Keep(int fd, off_t offset, off_t length, int advice, int answer) {
    KeepCall(CallOf(Libc::kPosixFadvise, fd, offset, length, advice), 0,
             answer);
  }
};

// It has also the size that it would need where the handle has no room for it.
// Of the handle it sets as many bytes as it then says that it has, which is not
// said here: a caller has to set all of them before (fs/fhandle.c:
// do_sys_name_to_handle, Linux v6.18).
template <>
struct Guarantee<&LibcNameToHandleAt>
    : AnswersUpTo<decltype(LibcNameToHandleAt), 0> {
  // AT_HANDLE_MNT_ID_UNIQUE of include/uapi/linux/fcntl.h, which <fcntl.h> does
  // not go with.
  static constexpr int kUniqueMountId = 0x001;
  static std::span<const char> Reads(int /*fd*/, CText /*path*/,
                                     struct file_handle *absl_nonnull handle,
                                     int *absl_nonnull /*mount*/,
                                     int /*flags*/) {
    return OneOf(&handle->handle_bytes);
  }
  static std::array<std::span<char>, 3> Fills(
      int /*fd*/, CText /*path*/, struct file_handle *absl_nonnull handle,
      int *absl_nonnull mount, int flags) {
    bool is_unique = (flags & kUniqueMountId) != 0;
    size_t room = handle->handle_bytes;
    return {SpanOf(reinterpret_cast<char *>(mount),
                   is_unique ? sizeof(uint64_t) : sizeof(int)),
            OneOf(handle),
            SpanOf(reinterpret_cast<char *>(handle),
                   sizeof(*handle) + (room <= MAX_HANDLE_SZ ? room : 0))
                .subspan(sizeof(*handle))};
  }
  static size_t Filled(int fd, CText path,
                       struct file_handle *absl_nonnull handle,
                       int *absl_nonnull mount, int flags, int answer) {
    if (answer == -1) return 0;
    auto [id, numbers, rest] = Fills(fd, path, handle, mount, flags);
    return id.size() + numbers.size();
  }
  static unsigned int Before(int /*fd*/, CText /*path*/,
                             struct file_handle *absl_nonnull handle,
                             int *absl_nonnull /*mount*/, int /*flags*/) {
    return handle->handle_bytes;
  }
  static bool Allows(int fd, CText path,
                     struct file_handle *absl_nonnull handle,
                     int *absl_nonnull mount, int flags, int answer,
                     unsigned int room) {
    return AnswersUpTo::Allows(fd, path, handle, mount, flags, answer) &&
           (answer == -1 || handle->handle_bytes <= room);
  }
  static void Keep(int fd, CText path, struct file_handle *absl_nonnull handle,
                   int *absl_nonnull mount, int flags, int answer,
                   unsigned int /*room*/) {
    KeepCall(CallOf(Libc::kNameToHandleAt, fd, Text(path.start), handle, mount,
                    flags),
             answer, ErrorOf(answer));
  }
};
// It answers the error itself too.
template <>
struct Guarantee<&LibcPthreadSigmask> {
  static std::array<Bytes, 1> Changes(int /*how*/,
                                      const sigset_t *absl_nonnull /*set*/,
                                      sigset_t *absl_nullable /*old*/) {
    return ErrorNumber();
  }
  static std::span<const char> Reads(int /*how*/,
                                     const sigset_t *absl_nonnull set,
                                     sigset_t *absl_nullable /*old*/) {
    return BytesAt(set);
  }
  static std::span<char> Fills(int /*how*/,
                               const sigset_t *absl_nonnull /*set*/,
                               sigset_t *absl_nullable old) {
    return old == nullptr ? std::span<char>() : OneOf(old).first(kSignalBytes);
  }
  static size_t Filled(int how, const sigset_t *absl_nonnull set,
                       sigset_t *absl_nullable old, int answer) {
    return answer == 0 ? Fills(how, set, old).size() : 0;
  }
  static bool Allows(int /*how*/, const sigset_t *absl_nonnull /*set*/,
                     sigset_t *absl_nullable /*old*/, int answer) {
    return answer == 0 || IsErrno(answer);
  }
  static void Keep(int how, const sigset_t *absl_nonnull set,
                   sigset_t *absl_nullable old, int answer) {
    KeepCall(CallOf(Libc::kPthreadSigmask, how, set), 0, answer);
    std::span<char> filled = Fills(how, set, old);
    if (answer == 0 && !filled.empty()) g_libc.filled = Load<uint64_t>(filled);
  }
};
// It fails only for no set (the code of glibc 2.41).
template <>
struct Guarantee<&LibcSigemptyset> {
  static std::span<char> Fills(sigset_t *absl_nonnull set) {
    return OneOf(set).first(kSignalBytes);
  }
  static size_t Filled(sigset_t *absl_nonnull /*set*/, int /*answer*/) {
    return kSignalBytes;
  }
  static bool Allows(sigset_t *absl_nonnull set, int answer) {
    return answer == 0 && Load<uint64_t>(Fills(set)) == 0;
  }
};
// The numbers of a struct sigaction, without what nobody sets between them.
template <>
struct Guarantee<&LibcSigaction> : AnswersUpTo<decltype(LibcSigaction), 0> {
  // The handler with its mask, the flags and the restorer.
  static constexpr size_t kNumbers = 3;
  template <typename T>
  static std::array<std::span<T>, kNumbers> NumbersOf(std::span<T> action) {
    if (action.empty()) return {};
    return {action.first(offsetof(struct sigaction, sa_mask) + kSignalBytes),
            action.subspan(offsetof(struct sigaction, sa_flags), sizeof(int)),
            action.subspan(offsetof(struct sigaction, sa_restorer))};
  }
  // The C library gives the kernel a restorer of its own.
  static std::array<std::span<const char>, 2> Reads(
      int /*signal*/, const struct sigaction *absl_nullable action,
      struct sigaction *absl_nullable /*old*/) {
    auto numbers = NumbersOf(BytesAt(action));
    return {numbers[0], numbers[1]};
  }
  // The C library copies all of its sigset_t, of which the kernel has written
  // only the start: the rest of it is changed, and not set.
  static std::array<std::span<char>, kNumbers + 1> Fills(
      int /*signal*/, const struct sigaction *absl_nullable /*action*/,
      struct sigaction *absl_nullable old) {
    if (old == nullptr) return {};
    auto [first, flags, restorer] = NumbersOf(OneOf(old));
    return {first, flags, restorer, OneOf(&old->sa_mask).subspan(kSignalBytes)};
  }
  static size_t Filled(int signal, const struct sigaction *absl_nullable action,
                       struct sigaction *absl_nullable old, int answer) {
    if (answer == -1) return 0;
    auto [first, flags, restorer, rest] = Fills(signal, action, old);
    return first.size() + flags.size() + restorer.size();
  }
  static void Keep(int signal, const struct sigaction *absl_nullable action,
                   struct sigaction *absl_nullable old, int answer) {
    LibcCall call = {.function = Libc::kSigaction};
    size_t kept = 0;
    AddTo(call, kept, signal);
    if (action != nullptr) {
      AddTo(call, kept, std::bit_cast<uint64_t>(action->sa_handler));
      AddTo(call, kept, action->sa_flags);
      AddTo(call, kept, Load<uint64_t>(BytesAt(&action->sa_mask)));
    }
    KeepCall(call, answer, ErrorOf(answer));
    if (answer == 0 && old != nullptr) {
      g_libc.filled = std::bit_cast<uint64_t>(old->sa_handler);
    }
  }
};

// It says of each descriptor what is ready, or nothing
// (fs/select.c:do_sys_poll, Linux v6.18).
template <>
struct Guarantee<&LibcPoll>
    : AnswersUpTo<decltype(LibcPoll), std::numeric_limits<int>::max()> {
  static auto Reads(struct pollfd *absl_nullable polled, nfds_t count,
                    int /*timeout*/) {
    return SpanOf(polled, count) | std::views::transform([](pollfd &one) {
             return std::span<const char>(
                 OneOf(&one).first(offsetof(struct pollfd, revents)));
           });
  }
  static auto Fills(struct pollfd *absl_nullable polled, nfds_t count,
                    int /*timeout*/) {
    return SpanOf(polled, count) | std::views::transform([](pollfd &one) {
             return OneOf(&one.revents);
           });
  }
  static size_t Filled(struct pollfd *absl_nullable /*polled*/, nfds_t count,
                       int /*timeout*/, int answer) {
    return answer == -1 ? 0 : count * sizeof(pollfd::revents);
  }
  static bool Allows(struct pollfd *absl_nullable polled, nfds_t count,
                     int timeout, int answer) {
    if (!AnswersUpTo::Allows(polled, count, timeout, answer)) return false;
    if (answer == -1) return true;
    return std::cmp_less_equal(answer, count) &&
           (answer != 0 ||
            std::ranges::all_of(SpanOf(polled, count), [](const pollfd &one) {
              return one.revents == 0;
            }));
  }
  static void Keep(struct pollfd *absl_nullable polled, nfds_t count,
                   int timeout, int answer) {
    constexpr nfds_t kPolled = 2;  // no proof asks for more
    LibcCall call = {.function = Libc::kPoll};
    size_t kept = 0;
    for (const pollfd &one : SpanOf(polled, std::min(count, kPolled))) {
      AddTo(call, kept, one.fd);
      AddTo(call, kept, int{one.events});
    }
    kept = 2 * kPolled;
    AddTo(call, kept, count);
    AddTo(call, kept, timeout);
    KeepCall(call, answer, ErrorOf(answer));
    if (answer == -1) return;
    for (const pollfd &one : SpanOf(polled, count)) {
      constexpr int kShort = 16;  // as many bits as `revents` has
      g_libc.filled =
          g_libc.filled << kShort | static_cast<uint16_t>(one.revents);
    }
  }
};

template <>
struct Guarantee<&LibcSocketpair> : AnswersUpTo<decltype(LibcSocketpair), 0> {
  static std::span<char> Fills(int /*domain*/, int /*type*/, int /*protocol*/,
                               int *absl_nonnull pair) {
    return SpanOf(reinterpret_cast<char *>(pair), 2 * sizeof(int));
  }
  static size_t Filled(int domain, int type, int protocol,
                       int *absl_nonnull pair, int answer) {
    return answer == 0 ? Fills(domain, type, protocol, pair).size() : 0;
  }
  static bool Allows(int domain, int type, int protocol, int *absl_nonnull pair,
                     int answer) {
    return AnswersUpTo::Allows(domain, type, protocol, pair, answer) &&
           (answer == -1 || std::ranges::all_of(SpanOf(pair, 2), [](int fd) {
              return fd >= 0;
            }));
  }
  static void Keep(int domain, int type, int protocol, int *absl_nonnull pair,
                   int answer) {
    KeepCall(CallOf(Libc::kSocketpair, domain, type, protocol), answer,
             ErrorOf(answer));
    constexpr int kInt = 32;  // as many bits as a descriptor has
    std::span<int> made = SpanOf(pair, 2);
    if (answer == 0) {
      g_libc.filled = AsNumber(made[0]) << kInt | AsNumber(made[1]);
    }
  }
};

}  // namespace bedrock

#endif  // BEDROCK_SYSCALLS_PROOF_LIBC_GUARANTEES_H_
