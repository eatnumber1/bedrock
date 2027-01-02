// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What the C library's calls answer (bedrock/guarantee.h), for what proves over
// them. Nothing proves it: it is owed (LIBC_STAND_IN in BUILD.bazel).
#ifndef BEDROCK_SYSCALLS_PROOF_LIBC_GUARANTEES_H_
#define BEDROCK_SYSCALLS_PROOF_LIBC_GUARANTEES_H_

#include <sys/types.h>

#include <array>
#include <cstdint>
#include <limits>
#include <utility>

#include "absl/base/nullability.h"
#include "bedrock/guarantee.h"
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

// It answers -1, and errno says why, or a number from 0 to `kMost`, and errno
// may then be any, as POSIX has it. It changes nothing else here.
template <typename Type, int64_t kMost>
struct AnswersUpTo;
template <typename Answer, typename... Arguments, int64_t kMost>
struct AnswersUpTo<Answer(Arguments...), kMost> {
  static std::array<Bytes, 1> Changes(Arguments... /*arguments*/) {
    return ErrorNumber();
  }
  static bool Allows(Arguments... /*arguments*/, Answer answer) {
    return (answer >= 0 && answer <= kMost) ||
           (answer == -1 && IsErrno(*LibcErrnoLocation()));
  }
};

// The same of one of `Libc`, of which a proof can ask how it was called.
template <typename Type, Libc kCall, int64_t kMost>
struct OfCall;
template <typename Answer, typename... Arguments, Libc kCall, int64_t kMost>
struct OfCall<Answer(Arguments...), kCall, kMost>
    : AnswersUpTo<Answer(Arguments...), kMost> {
  static void Keep(Arguments... arguments, Answer answer) {
    KeepCall(CallOf(kCall, arguments...), answer, ErrorOf(answer));
  }
};
template <typename Type, Libc kCall>
using AnswersZero = OfCall<Type, kCall, 0>;
template <typename Type, Libc kCall>
using AnswersInt = OfCall<Type, kCall, std::numeric_limits<int>::max()>;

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
template <>
struct Guarantee<&LibcPrctl> : AnswersZero<decltype(LibcPrctl), Libc::kPrctl> {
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
template <>
struct Guarantee<&LibcFcntl> : AnswersInt<decltype(LibcFcntl), Libc::kFcntl> {};
template <>
struct Guarantee<&LibcFsmount>
    : AnswersInt<decltype(LibcFsmount), Libc::kFsmount> {};
template <>
struct Guarantee<&LibcInotifyInit1>
    : AnswersInt<decltype(LibcInotifyInit1), Libc::kInotifyInit1> {};
template <>
struct Guarantee<&LibcIoctl> : AnswersInt<decltype(LibcIoctl), Libc::kIoctl> {};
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

}  // namespace bedrock

#endif  // BEDROCK_SYSCALLS_PROOF_LIBC_GUARANTEES_H_
