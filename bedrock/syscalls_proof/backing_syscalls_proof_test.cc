// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The wrappers of bedrock/backing_syscalls.cc, as they are, over the wrappers
// of bedrock/syscalls.cc, as they are, over any answer of the C library
// (libc_stubs.cc). Proved of each Backing* function and of each overload on a
// BackingFd, with any numbers and names of one byte, what
// syscalls_proof_test.cc proves of the wrapper that it hands on to: one call,
// of its own arguments, each in its place, whose errno or answer comes back,
// and each descriptor that was made is owned. And:
// - BackingDirFd::kCwd is AT_FDCWD;
// - a call that has no form for a descriptor gets the path that ProcFdPath
//   (proof_only/proc_path_stub.cc) makes of that descriptor, and is refused
//   where it would stop at the link that the path ends in.
//
// Not covered: what syscalls_proof_test.cc does not cover; the text of
// ProcFdPath; the templates of ioctl(2), and readlink, whose buffer of 4096
// bytes comes back from a call that readlinkat's proof has.
#include <fcntl.h>
#include <linux/mount.h>
#include <sys/inotify.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <limits>
#include <optional>
#include <span>
#include <utility>

#include "absl/base/attributes.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "bedrock/backing_fd.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/proof/proved_test.h"
#include "bedrock/syscalls.h"
#include "bedrock/syscalls_proof/expect.h"
#include "bedrock/syscalls_proof/libc_calls.h"

namespace bedrock {
namespace {

// Any backing descriptor that an open can make, or none.
class AnyBacking {
 public:
  AnyBacking() : AnyBacking(syscalls::openat(BackingDirFd::kCwd, "a", 0)) {}
  bool made() const { return number != -1; }
  const BackingFd &get() const ABSL_ATTRIBUTE_LIFETIME_BOUND { return fd_; }
  int number;

 private:
  explicit AnyBacking(absl::StatusOr<BackingFd> opened)
      : number(static_cast<int>(g_libc.answer)) {
    if (g_libc.error == 0) fd_ = *std::move(opened);
    g_libc = {};
  }
  BackingFd fd_;
};

// A call that is refused before it is made.
void ExpectNoCall(const absl::Status &status) {
  EXPECT_TRUE(absl::IsInvalidArgument(status));
  EXPECT_EQ(g_libc.calls, 0);
}

// The stand-in of ProcFdPath was last asked for the path of `fd`, whose first
// member is its FileDescriptor.
void ExpectPathOf(const BackingFd &fd) {
  EXPECT_TRUE(g_path_of == &fd);
  g_path_of = nullptr;
}

PROOF(BackingSyscallsProofTest, Twins) {
  AnyDescriptor fd("fd");
  AnyDescriptor other("other");
  AnyName path("path");
  AnyName name("name");
  AnyRoom room("count");
  void *bytes = room.bytes;
  std::span<char> chars = room.all();
  size_t count = room.count;
  off_t offset = AnyLong("offset");
  int64_t other_offset = AnyLong("other_offset");
  int flags = AnyInt("flags");
  auto unsigned_flags = static_cast<unsigned int>(flags);
  uint32_t mode = Any32("mode");
  AnyParts iov;
  ExpectNumber(BackingRead(fd.get(), bytes, count),
               CallOf(Libc::kRead, fd.number, bytes, count));
  ExpectNumber(BackingWrite(fd.get(), bytes, count),
               CallOf(Libc::kWrite, fd.number, bytes, count));
  ExpectNumber(BackingReadv(fd.get(), iov.data(), iov.count),
               CallOf(Libc::kReadv, fd.number, iov.data(), iov.count));
  ExpectNumber(BackingWritev(fd.get(), iov.data(), iov.count),
               CallOf(Libc::kWritev, fd.number, iov.data(), iov.count));
  ExpectNumber(BackingPread(fd.get(), bytes, count, offset),
               CallOf(Libc::kPread, fd.number, bytes, count, offset));
  ExpectNumber(BackingPwrite(fd.get(), bytes, count, offset),
               CallOf(Libc::kPwrite, fd.number, bytes, count, offset));
  ExpectNumber(BackingPreadv(fd.get(), iov.data(), iov.count, offset),
               CallOf(Libc::kPreadv, fd.number, iov.data(), iov.count, offset));
  ExpectNumber(
      BackingPwritev(fd.get(), iov.data(), iov.count, offset),
      CallOf(Libc::kPwritev, fd.number, iov.data(), iov.count, offset));
  ExpectNumber(BackingGetdents64(fd.get(), bytes, count),
               CallOf(Libc::kGetdents64, fd.number, bytes, count));
  ExpectNumber(BackingLseek(fd.get(), offset, flags),
               CallOf(Libc::kLseek, fd.number, offset, flags));
  ExpectNumber(BackingCopyFileRange(fd.get(), offset, other.get(), other_offset,
                                    count, unsigned_flags),
               CallOf(Libc::kCopyFileRange, fd.number, offset, other.number,
                      other_offset, count, flags));
  ExpectNumber(BackingReadlinkat(fd.get(), path.view(), chars.data(), count),
               CallOf(Libc::kReadlinkat, fd.number, path.text(), bytes, count));
  ExpectNumber(BackingFgetxattr(fd.get(), name.view(), bytes, count),
               CallOf(Libc::kFgetxattr, fd.number, name.text(), bytes, count));
  ExpectNumber(BackingFlistxattr(fd.get(), chars.data(), count),
               CallOf(Libc::kFlistxattr, fd.number, bytes, count));
  ExpectFilled(BackingFstatvfs(fd.get()), CallOf(Libc::kFstatvfs, fd.number));
  ExpectFilled(BackingFstat(fd.get()), CallOf(Libc::kFstat, fd.number));
  ExpectFilled(BackingFstatfs(fd.get()), CallOf(Libc::kFstatfs, fd.number));
  ExpectFilled(BackingFstatat(fd.get(), path.view(), flags),
               CallOf(Libc::kFstatat, fd.number, path.text(), flags));
  ExpectFilled(BackingStatx(fd.get(), path.view(), flags, mode),
               CallOf(Libc::kStatx, fd.number, path.text(), flags, mode));
  ExpectNumber(
      BackingPwritev2(fd.get(), iov.both, offset, flags),
      CallOf(Libc::kPwritev2, fd.number, iov.data(), 2, offset, flags));
  ExpectNumber(BackingGetxattr(path.view(), name.view(), bytes, count),
               CallOf(Libc::kGetxattr, path.text(), name.text(), bytes, count));
  ExpectNumber(BackingListxattr(path.view(), chars.data(), count),
               CallOf(Libc::kListxattr, path.text(), bytes, count));
}

PROOF(BackingSyscallsProofTest, TwinsThatChange) {
  AnyDescriptor fd("fd");
  AnyDescriptor other("other");
  AnyName path("path");
  AnyName name("name");
  char byte = 0;
  size_t count = Any64("count");
  off_t offset = AnyLong("offset");
  int64_t length = AnyLong("length");
  int flags = AnyInt("flags");
  auto unsigned_flags = static_cast<unsigned int>(flags);
  uint32_t mode = Any32("mode");
  uint32_t owner = Any32("owner");
  uint32_t group = Any32("group");
  std::array<struct timespec, 2> times = {};
  std::array<uint8_t, 2> value = {};
  struct file_handle handle = {};
  int mount_id = 0;
  ExpectDescriptor(
      BackingOpenat(fd.get(), path.view(), flags, mode),
      CallOf(Libc::kOpenat, fd.number, path.text(), flags | O_CLOEXEC, mode));
  ExpectDescriptor(
      BackingOpenByHandleAt(fd.get(), handle, flags),
      CallOf(Libc::kOpenByHandleAt, fd.number, &handle, flags | O_CLOEXEC));
  int others = flags & ~syscalls::kHandleUniqueMountId;
  ExpectDone(
      BackingNameToHandleAt(fd.get(), path.view(), handle, mount_id, others),
      CallOf(Libc::kNameToHandleAt, fd.number, path.text(), &handle, &mount_id,
             others));
  ExpectDone(BackingFsetxattr(fd.get(), name.view(), value, flags),
             CallOf(Libc::kFsetxattr, fd.number, name.text(), value.data(),
                    value.size(), flags));
  ExpectDone(BackingFremovexattr(fd.get(), name.view()),
             CallOf(Libc::kFremovexattr, fd.number, name.text()));
  ExpectDone(BackingFchmodat(fd.get(), path.view(), mode, flags),
             CallOf(Libc::kFchmodat, fd.number, path.text(), mode, flags));
  ExpectDone(
      BackingUtimensat(fd.get(), path.view(), times.data(), flags),
      CallOf(Libc::kUtimensat, fd.number, path.text(), times.data(), flags));
  ExpectDone(
      BackingLinkat(fd.get(), path.view(), other.get(), name.view(), flags),
      CallOf(Libc::kLinkat, fd.number, path.text(), other.number, name.text(),
             flags));
  ExpectDone(BackingUnlinkat(fd.get(), path.view(), flags),
             CallOf(Libc::kUnlinkat, fd.number, path.text(), flags));
  ExpectDone(BackingRenameat2(fd.get(), path.view(), other.get(), name.view(),
                              unsigned_flags),
             CallOf(Libc::kRenameat2, fd.number, path.text(), other.number,
                    name.text(), flags));
  ExpectDone(BackingMkdirat(fd.get(), path.view(), mode),
             CallOf(Libc::kMkdirat, fd.number, path.text(), mode));
  ExpectDone(BackingMknodat(fd.get(), path.view(), mode, count),
             CallOf(Libc::kMknodat, fd.number, path.text(), mode, count));
  ExpectDone(BackingSymlinkat(name.view(), fd.get(), path.view()),
             CallOf(Libc::kSymlinkat, name.text(), fd.number, path.text()));
  ExpectDone(BackingFchmod(fd.get(), mode),
             CallOf(Libc::kFchmod, fd.number, mode));
  ExpectDone(
      BackingFchownat(fd.get(), path.view(), owner, group, flags),
      CallOf(Libc::kFchownat, fd.number, path.text(), owner, group, flags));
  ExpectDone(BackingFutimens(fd.get(), times.data()),
             CallOf(Libc::kFutimens, fd.number, times.data()));
  ExpectDone(BackingFtruncate(fd.get(), length),
             CallOf(Libc::kFtruncate, fd.number, length));
  ExpectDone(BackingFsync(fd.get()), CallOf(Libc::kFsync, fd.number));
  ExpectDone(BackingFdatasync(fd.get()), CallOf(Libc::kFdatasync, fd.number));
  ExpectDone(BackingSyncfs(fd.get()), CallOf(Libc::kSyncfs, fd.number));
  ExpectDone(BackingFallocate(fd.get(), flags, offset, length),
             CallOf(Libc::kFallocate, fd.number, flags, offset, length));
  ExpectDone(BackingPosixFadvise(fd.get(), offset, length, flags),
             CallOf(Libc::kPosixFadvise, fd.number, offset, length, flags));
  ExpectDone(BackingFaccessat(fd.get(), path.view(), flags, 1),
             CallOf(Libc::kFaccessat, fd.number, path.text(), flags, 1));
  ExpectDone(BackingFchmodat2(fd.get(), path.view(), mode, flags),
             CallOf(Libc::kFchmodat2, fd.number, path.text(), mode, flags));
  ExpectDone(BackingSetxattr(path.view(), name.view(), value, flags),
             CallOf(Libc::kSetxattr, path.text(), name.text(), value.data(),
                    value.size(), flags));
  ExpectDone(BackingRemovexattr(path.view(), name.view()),
             CallOf(Libc::kRemovexattr, path.text(), name.text()));
  ExpectDone(BackingTruncate(path.view(), length),
             CallOf(Libc::kTruncate, path.text(), length));
  ExpectDone(BackingSyncFileRange(fd.get(), offset, length, unsigned_flags),
             CallOf(Libc::kSyncFileRange, fd.number, offset, length, flags));
  // The wait for the last byte of all, and the write of the whole file.
  ExpectDone(BackingUnheardError(fd.get()),
             CallOf(Libc::kSyncFileRange, fd.number,
                    std::numeric_limits<int64_t>::max() - 1, 1,
                    SYNC_FILE_RANGE_WAIT_BEFORE));
  ExpectDone(BackingWriteOut(fd.get()),
             CallOf(Libc::kSyncFileRange, fd.number, 0, 0,
                    SYNC_FILE_RANGE_WAIT_BEFORE | SYNC_FILE_RANGE_WRITE |
                        SYNC_FILE_RANGE_WAIT_AFTER));
  ExpectDone(BackingMount("s", path.view(), "t", count, &byte),
             CallOf(Libc::kMount, uint64_t{'s'}, path.text(), uint64_t{'t'},
                    count, &byte));
  ExpectDone(BackingUmount2(path.view(), flags),
             CallOf(Libc::kUmount2, path.text(), flags));
}

PROOF(BackingSyscallsProofTest, Overloads) {
  AnyBacking fd;
  AnyBacking other;
  if (!fd.made() || !other.made()) return;
  AnyName path("path");
  AnyName name("name");
  AnyRoom room("count");
  void *bytes = room.bytes;
  std::span<char> chars = room.all();
  size_t count = room.count;
  off_t offset = AnyLong("offset");
  int64_t other_offset = AnyLong("other_offset");
  int flags = AnyInt("flags");
  auto unsigned_flags = static_cast<unsigned int>(flags);
  uint32_t mode = Any32("mode");
  AnyParts iov;
  ExpectNumber(syscalls::read(fd.get(), bytes, count),
               CallOf(Libc::kRead, fd.number, bytes, count));
  ExpectNumber(syscalls::write(fd.get(), bytes, count),
               CallOf(Libc::kWrite, fd.number, bytes, count));
  ExpectNumber(syscalls::readv(fd.get(), iov.data(), iov.count),
               CallOf(Libc::kReadv, fd.number, iov.data(), iov.count));
  ExpectNumber(syscalls::writev(fd.get(), iov.data(), iov.count),
               CallOf(Libc::kWritev, fd.number, iov.data(), iov.count));
  ExpectNumber(syscalls::pread(fd.get(), bytes, count, offset),
               CallOf(Libc::kPread, fd.number, bytes, count, offset));
  ExpectNumber(syscalls::pwrite(fd.get(), bytes, count, offset),
               CallOf(Libc::kPwrite, fd.number, bytes, count, offset));
  ExpectNumber(syscalls::preadv(fd.get(), iov.data(), iov.count, offset),
               CallOf(Libc::kPreadv, fd.number, iov.data(), iov.count, offset));
  ExpectNumber(
      syscalls::pwritev(fd.get(), iov.data(), iov.count, offset),
      CallOf(Libc::kPwritev, fd.number, iov.data(), iov.count, offset));
  ExpectNumber(syscalls::fcntl<F_GETFD>(fd.get()),
               CallOf(Libc::kFcntl, fd.number, F_GETFD, 0));
  ExpectNumber(syscalls::fcntl<F_GETFL>(fd.get()),
               CallOf(Libc::kFcntl, fd.number, F_GETFL, 0));
  ExpectNumber(syscalls::getdents64(fd.get(), bytes, count),
               CallOf(Libc::kGetdents64, fd.number, bytes, count));
  ExpectNumber(syscalls::lseek(fd.get(), offset, flags),
               CallOf(Libc::kLseek, fd.number, offset, flags));
  ExpectNumber(syscalls::copy_file_range(fd.get(), offset, other.get(),
                                         other_offset, count, unsigned_flags),
               CallOf(Libc::kCopyFileRange, fd.number, offset, other.number,
                      other_offset, count, flags));
  ExpectNumber(syscalls::readlinkat(BackingDirFd(fd.get()), path.view(),
                                    chars.data(), count),
               CallOf(Libc::kReadlinkat, fd.number, path.text(), bytes, count));
  ExpectNumber(syscalls::fgetxattr(fd.get(), name.view(), bytes, count),
               CallOf(Libc::kFgetxattr, fd.number, name.text(), bytes, count));
  ExpectNumber(syscalls::flistxattr(fd.get(), chars.data(), count),
               CallOf(Libc::kFlistxattr, fd.number, bytes, count));
  ExpectFilled(syscalls::fstatvfs(fd.get()),
               CallOf(Libc::kFstatvfs, fd.number));
  ExpectFilled(syscalls::fstat(fd.get()), CallOf(Libc::kFstat, fd.number));
  ExpectFilled(syscalls::fstatfs(fd.get()), CallOf(Libc::kFstatfs, fd.number));
  ExpectFilled(syscalls::fstatat(BackingDirFd(fd.get()), path.view(), flags),
               CallOf(Libc::kFstatat, fd.number, path.text(), flags));
  ExpectFilled(
      syscalls::statx(BackingDirFd(fd.get()), path.view(), flags, mode),
      CallOf(Libc::kStatx, fd.number, path.text(), flags, mode));
}

PROOF(BackingSyscallsProofTest, OverloadsThatChange) {
  AnyBacking fd;
  AnyBacking other;
  if (!fd.made() || !other.made()) return;
  AnyName path("path");
  AnyName name("name");
  size_t count = Any64("count");
  off_t offset = AnyLong("offset");
  int64_t length = AnyLong("length");
  int flags = AnyInt("flags");
  auto unsigned_flags = static_cast<unsigned int>(flags);
  uint32_t mode = Any32("mode");
  uint32_t owner = Any32("owner");
  uint32_t group = Any32("group");
  std::array<struct timespec, 2> times = {};
  std::array<uint8_t, 2> value = {};
  struct file_handle handle = {};
  int mount_id = 0;
  ExpectDone(syscalls::fcntl<F_SETFL>(fd.get(), flags),
             CallOf(Libc::kFcntl, fd.number, F_SETFL, flags));
  ExpectDescriptor(
      syscalls::openat(BackingDirFd(fd.get()), path.view(), flags, mode),
      CallOf(Libc::kOpenat, fd.number, path.text(), flags | O_CLOEXEC, mode));
  ExpectDescriptor(
      syscalls::open_by_handle_at(fd.get(), handle, flags),
      CallOf(Libc::kOpenByHandleAt, fd.number, &handle, flags | O_CLOEXEC));
  int others = flags & ~syscalls::kHandleUniqueMountId;
  ExpectDone(syscalls::name_to_handle_at(BackingDirFd(fd.get()), path.view(),
                                         handle, mount_id, others),
             CallOf(Libc::kNameToHandleAt, fd.number, path.text(), &handle,
                    &mount_id, others));
  ExpectDone(syscalls::fsetxattr(fd.get(), name.view(), value, flags),
             CallOf(Libc::kFsetxattr, fd.number, name.text(), value.data(),
                    value.size(), flags));
  ExpectDone(syscalls::fremovexattr(fd.get(), name.view()),
             CallOf(Libc::kFremovexattr, fd.number, name.text()));
  ExpectDone(
      syscalls::fchmodat(BackingDirFd(fd.get()), path.view(), mode, flags),
      CallOf(Libc::kFchmodat, fd.number, path.text(), mode, flags));
  ExpectDone(
      syscalls::utimensat(BackingDirFd(fd.get()), path.view(), times.data(),
                          flags),
      CallOf(Libc::kUtimensat, fd.number, path.text(), times.data(), flags));
  ExpectDone(syscalls::linkat(BackingDirFd(fd.get()), path.view(),
                              BackingDirFd(other.get()), name.view(), flags),
             CallOf(Libc::kLinkat, fd.number, path.text(), other.number,
                    name.text(), flags));
  ExpectDone(syscalls::unlinkat(BackingDirFd(fd.get()), path.view(), flags),
             CallOf(Libc::kUnlinkat, fd.number, path.text(), flags));
  ExpectDone(syscalls::renameat2(BackingDirFd(fd.get()), path.view(),
                                 BackingDirFd(other.get()), name.view(),
                                 unsigned_flags),
             CallOf(Libc::kRenameat2, fd.number, path.text(), other.number,
                    name.text(), flags));
  ExpectDone(syscalls::mkdirat(BackingDirFd(fd.get()), path.view(), mode),
             CallOf(Libc::kMkdirat, fd.number, path.text(), mode));
  ExpectDone(
      syscalls::mknodat(BackingDirFd(fd.get()), path.view(), mode, count),
      CallOf(Libc::kMknodat, fd.number, path.text(), mode, count));
  ExpectDone(
      syscalls::symlinkat(name.view(), BackingDirFd(fd.get()), path.view()),
      CallOf(Libc::kSymlinkat, name.text(), fd.number, path.text()));
  ExpectDone(syscalls::fchmod(fd.get(), mode),
             CallOf(Libc::kFchmod, fd.number, mode));
  ExpectDone(
      syscalls::fchownat(BackingDirFd(fd.get()), path.view(), owner, group,
                         flags),
      CallOf(Libc::kFchownat, fd.number, path.text(), owner, group, flags));
  ExpectDone(syscalls::futimens(fd.get(), times.data()),
             CallOf(Libc::kFutimens, fd.number, times.data()));
  ExpectDone(syscalls::ftruncate(fd.get(), length),
             CallOf(Libc::kFtruncate, fd.number, length));
  ExpectDone(syscalls::fsync(fd.get()), CallOf(Libc::kFsync, fd.number));
  ExpectDone(syscalls::fdatasync(fd.get()),
             CallOf(Libc::kFdatasync, fd.number));
  ExpectDone(syscalls::syncfs(fd.get()), CallOf(Libc::kSyncfs, fd.number));
  ExpectDone(syscalls::fallocate(fd.get(), flags, offset, length),
             CallOf(Libc::kFallocate, fd.number, flags, offset, length));
  ExpectDescriptor(syscalls::open_tree(fd.get(), path.view(), unsigned_flags),
                   CallOf(Libc::kOpenTree, fd.number, path.text(),
                          unsigned_flags | OPEN_TREE_CLOEXEC));
  // The current directory is no descriptor.
  ExpectDescriptor(
      syscalls::openat(BackingDirFd::kCwd, path.view(), flags, mode),
      CallOf(Libc::kOpenat, AT_FDCWD, path.text(), flags | O_CLOEXEC, mode));
  ExpectDone(syscalls::linkat(BackingDirFd::kCwd, path.view(),
                              BackingDirFd(fd.get()), name.view(), flags),
             CallOf(Libc::kLinkat, AT_FDCWD, path.text(), fd.number,
                    name.text(), flags));
  AnyDescriptor fanotify("fanotify");
  ExpectDone(syscalls::fanotify_mark(fanotify.get(), unsigned_flags, count,
                                     BackingDirFd(fd.get()), path.view()),
             CallOf(Libc::kFanotifyMark, fanotify.number, flags, count,
                    fd.number, path.text()));
  ExpectDone(
      syscalls::fanotify_mark(fanotify.get(), unsigned_flags, count,
                              BackingDirFd::kCwd, std::nullopt),
      CallOf(Libc::kFanotifyMark, fanotify.number, flags, count, AT_FDCWD, 0));
}

PROOF(BackingSyscallsProofTest, ByTheProcPath) {
  AnyBacking fd;
  if (!fd.made()) return;
  AnyName name("name");
  AnyRoom room("count");
  void *bytes = room.bytes;
  std::span<char> chars = room.all();
  size_t count = room.count;
  int64_t length = AnyLong("length");
  int flags = AnyInt("flags");
  uint32_t mode = Any32("mode");
  std::array<struct timespec, 2> times = {};
  std::array<uint8_t, 2> value = {};
  ExpectNumber(syscalls::getxattr(fd.get(), name.view(), bytes, count),
               CallOf(Libc::kGetxattr, kProcText, name.text(), bytes, count));
  ExpectPathOf(fd.get());
  ExpectNumber(syscalls::listxattr(fd.get(), chars.data(), count),
               CallOf(Libc::kListxattr, kProcText, bytes, count));
  ExpectPathOf(fd.get());
  ExpectDone(syscalls::setxattr(fd.get(), name.view(), value, flags),
             CallOf(Libc::kSetxattr, kProcText, name.text(), value.data(),
                    value.size(), flags));
  ExpectPathOf(fd.get());
  ExpectDone(syscalls::removexattr(fd.get(), name.view()),
             CallOf(Libc::kRemovexattr, kProcText, name.text()));
  ExpectPathOf(fd.get());
  ExpectDone(syscalls::truncate(fd.get(), length),
             CallOf(Libc::kTruncate, kProcText, length));
  ExpectPathOf(fd.get());
  ExpectDone(syscalls::fchmodat(fd.get(), mode),
             CallOf(Libc::kFchmodat, AT_FDCWD, kProcText, mode, 0));
  ExpectPathOf(fd.get());
  ExpectDone(syscalls::utimensat(fd.get(), times.data()),
             CallOf(Libc::kUtimensat, AT_FDCWD, kProcText, times.data(), 0));
  ExpectPathOf(fd.get());
}

// These two are refused where the last step of the path would be the link
// itself, with flags that say not to follow it or to make a new file there.
PROOF(BackingSyscallsProofTest, WatchedAtTheLink) {
  AnyBacking fd;
  if (!fd.made()) return;
  AnyDescriptor inotify("inotify");
  uint32_t mask = Any32("mask");
  absl::StatusOr<int> watch =
      syscalls::inotify_add_watch(inotify.get(), fd.get(), mask);
  if ((mask & IN_DONT_FOLLOW) != 0) {
    ExpectNoCall(watch.status());
  } else {
    ExpectPathOf(fd.get());
    ExpectNumber(
        watch, CallOf(Libc::kInotifyAddWatch, inotify.number, kProcText, mask));
  }
}

PROOF(BackingSyscallsProofTest, OpenedAtTheLink) {
  AnyBacking fd;
  if (!fd.made()) return;
  int flags = AnyInt("flags");
  uint32_t mode = Any32("mode");
  bool link = (flags & O_NOFOLLOW) != 0;
  bool new_file = (flags & O_CREAT) != 0 && (flags & O_EXCL) != 0;
  absl::StatusOr<BackingFd> opened = syscalls::open(fd.get(), flags, mode);
  if (link || new_file) {
    ExpectNoCall(opened.status());
  } else {
    ExpectPathOf(fd.get());
    ExpectDescriptor(std::move(opened),
                     CallOf(Libc::kOpen, kProcText, flags | O_CLOEXEC, mode));
  }
}

}  // namespace
}  // namespace bedrock
