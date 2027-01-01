// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What the stand-ins for the C library's calls (libc_stubs.cc) keep of the
// call that a wrapper of bedrock/syscalls.cc made, for the proofs of
// syscalls_proof_test.cc.
#ifndef BEDROCK_SYSCALLS_PROOF_LIBC_CALLS_H_
#define BEDROCK_SYSCALLS_PROOF_LIBC_CALLS_H_

#include <fcntl.h>

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>

#include "absl/base/nullability.h"
#include "bedrock/span_of.h"

namespace bedrock {

// The C library's functions. Those that go through syscall(2) are named after
// their call.
enum class Libc : uint8_t {
  kNone,
  kChdir,
  kChmod,
  kChroot,
  kClockGettime,
  kCopyFileRange,
  kEventfd,
  kEventfdRead,
  kEventfdWrite,
  kFaccessat,
  kFallocate,
  kFanotifyInit,
  kFanotifyMark,
  kFchdir,
  kFchmod,
  kFchmodat,
  kFchmodat2,
  kFchownat,
  kFcntl,
  kFdatasync,
  kFgetxattr,
  kFlistxattr,
  kFremovexattr,
  kFsconfig,
  kFsetxattr,
  kFsmount,
  kFsopen,
  kFspick,
  kFstat,
  kFstatat,
  kFstatfs,
  kFstatvfs,
  kFsync,
  kFtruncate,
  kFutimens,
  kGetcwd,
  kGetdents64,
  kGetrlimit,
  kGetxattr,
  kInotifyAddWatch,
  kInotifyInit1,
  kInotifyRmWatch,
  kIoctl,
  kLinkat,
  kListxattr,
  kLseek,
  kMadvise,
  kMincore,
  kMkdir,
  kMkdirat,
  kMkdtemp,
  kMknodat,
  kMkostemp,
  kMmap,
  kMount,
  kMountSetattr,
  kMoveMount,
  kMsync,
  kMunmap,
  kNameToHandleAt,
  kNanosleep,
  kOpen,
  kOpenByHandleAt,
  kOpenTree,
  kOpenat,
  kOpenat2,
  kPidfdGetfd,
  kPidfdOpen,
  kPidfdSendSignal,
  kPoll,
  kPosixFadvise,
  kPrctl,
  kPread,
  kPreadv,
  kPreadv2,
  kProcessVmReadv,
  kPthreadSigmask,
  kPwrite,
  kPwritev,
  kPwritev2,
  kQuotactl,
  kQuotactlFd,
  kRead,
  kReadlink,
  kReadlinkat,
  kReadv,
  kRealpath,
  kRecvmsg,
  kRemovexattr,
  kRename,
  kRenameat2,
  kRmdir,
  kSend,
  kSendmsg,
  kSetns,
  kSetresgid,
  kSetresgidOfThread,
  kSetresuid,
  kSetresuidOfThread,
  kSetrlimit,
  kSetsid,
  kSetxattr,
  kSigaction,
  kSignalfd,
  kSocketpair,
  kStat,
  kStatfs,
  kStatmount,
  kStatx,
  kSymlink,
  kSymlinkat,
  kSyncFileRange,
  kSyncfs,
  kTruncate,
  kUmount2,
  kUname,
  kUnlink,
  kUnlinkat,
  kUnshare,
  kUtimensat,
  kWrite,
  kWritev,
};

// An argument as one number: a pointer's address, and of a smaller one its
// bits, without a sign.
template <typename T>
uint64_t AsNumber(T argument) {
  if constexpr (std::is_pointer_v<T>) {
    return std::bit_cast<uint64_t>(argument);
  } else {
    return static_cast<uint64_t>(
        static_cast<std::make_unsigned_t<T>>(argument));
  }
}

// A text as one number: its first byte and the one after. 0 for none.
inline uint64_t Text(const void *absl_nullable text) {
  if (text == nullptr) return 0;
  std::span<const unsigned char> bytes =
      SpanOf(static_cast<const unsigned char *>(text), 2);
  constexpr int kByte = 8;  // as many bits as a byte has
  return uint64_t{bytes[0]} | uint64_t{bytes[1]} << kByte;
}

// A text that a call is given: where its first byte is, or a null pointer. The
// C library has a `const char *`. So a guarantee can tell it from other memory.
struct CText {
  const void *absl_nullable start;
};

// What the record of a call has of an argument.
template <typename T>
auto AsKept(T argument) {
  if constexpr (std::is_same_v<T, CText>) {
    return Text(argument.start);
  } else {
    return argument;
  }
}

// Those of a call with a lock (LockCallOf), more than any call has.
constexpr size_t kMostArguments = 7;

// A call and what it was given. A text is its first byte and the one after.
struct LibcCall {
  Libc function = Libc::kNone;
  std::array<uint64_t, kMostArguments> arguments = {};
};

template <typename... T>
LibcCall CallOf(Libc function, T... arguments) {
  static_assert(sizeof...(arguments) <= kMostArguments);
  return {.function = function, .arguments = {AsNumber(arguments)...}};
}

// fcntl(2) with a lock, which counts as its numbers.
inline LibcCall LockCallOf(int fd, int command, const struct flock &lock) {
  return CallOf(Libc::kFcntl, fd, command, lock.l_type, lock.l_whence,
                lock.l_start, lock.l_len, lock.l_pid);
}

struct LibcCalls {
  int calls = 0;
  LibcCall last;
  // What it said: any errno, or 0 and any answer that it has.
  int error = 0;
  int64_t answer = 0;
  // The first number in the struct that it filled.
  uint64_t filled = 0;
  // statmount(2) alone: the flags of the superblock.
  uint32_t superblock = 0;
  // Of read(2) alone: whether it fills the first of the bytes.
  bool reads = false;
  // recvmsg(2): how many descriptors came, and that more were sent.
  uint32_t received = 0;
  bool cut = false;
  // close(2), which is no call of those above.
  int closes = 0;
  int closed = -1;
  int closed_before = -1;
  int close_error = 0;
};
// Named proof_, as the state of the stubs is (crux.bzl).
// What the stand-in for ProcFdPath (proc_path_stub.cc) was last asked for, and
// its text, as a call gets it.
extern const void *absl_nullable g_path_of asm("proof_path_of");
constexpr uint64_t kProcText = uint64_t{'/'} | uint64_t{'N'} << 8;

extern LibcCalls g_libc __asm__("proof_libc_calls");

// What a stand-in does when it has its answer. `error` is 0 if the call did not
// fail.
void KeepCall(const LibcCall &call, int64_t answer, int error);
void KeepClose(int fd, int error);

}  // namespace bedrock

#endif  // BEDROCK_SYSCALLS_PROOF_LIBC_CALLS_H_
