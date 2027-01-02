// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The wrappers of bedrock/syscalls.cc, as they are, over any answer of the C
// library (libc_stubs.cc). Proved of each one that is called here, with any
// numbers, and names of one byte that nothing ends in the caller's memory:
// - it makes its call, once, with its own arguments, each in its place;
// - where the call fails it returns an error with that call's errno, and else
//   what the call answered. A count is then what the call gave, so no more than
//   was asked for (but for the size of an extended attribute, or of their
//   names, which a count of 0 asks for). The errno that a call leaves without
//   failing is not looked at;
// - a descriptor that a call makes is owned: it is closed once, when its owner
//   ends, and no other is.
//
// Not covered: longer names, and one with a NUL in it; the texts of the errors;
// of a struct that a call fills, all but the first eight bytes; poll(2) of
// other than two entries, or of them with a timeout
// (poll_timeout_proof_test.cc); recvmsg(2) where more than one descriptor is
// asked for; that a text of the C library's is freed; a message with more than
// one header of control data; what statmount(2) says it filled in, and
// statmount_id_maps as a whole; ioctl(2) with an argument
// (ioctl_proof_test.cc); the clocks (FileClockNow, FineClockNow); the wrappers
// that have no failure (getpid and its like, umask, sync, page_size); and those
// of a thread's fsuid, fsgid, groups and capabilities, which the proof of
// RunAsCaller in dircachefs has.
//
// include-cleaner attributes sigset_t to this one, and looks for SIG_IGN in
// <signal.h>, not <csignal>.
#include <bits/types/sigset_t.h>
#include <fcntl.h>
#include <linux/btrfs.h>
#include <linux/fanotify.h>
#include <linux/limits.h>
#include <linux/loop.h>
#include <linux/mount.h>
#include <linux/nsfs.h>
#include <linux/openat2.h>
#include <linux/prctl.h>
#include <linux/random.h>
// NOLINTNEXTLINE(modernize-deprecated-headers): the macro's header
#include <signal.h>
#include <sys/mount.h>
#include <sys/resource.h>

#include <array>
#include <bit>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "bedrock/fd.h"
#include "bedrock/proof/proved_test.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/syscalls.h"
#include "bedrock/syscalls_proof/expect.h"
#include "bedrock/syscalls_proof/libc_calls.h"

namespace bedrock {
namespace {

PROOF(SyscallsProofTest, Transfers) {
  AnyDescriptor fd("fd");
  AnyDescriptor other("other fd");
  AnyName path("path");
  AnyName name("name");
  AnyRoom room("count");
  void *bytes = room.bytes;
  std::span<char> chars = room.all();
  size_t count = room.count;
  off_t offset = AnyLong("offset");
  off_t other_offset = AnyLong("other offset");
  int flags = AnyInt("flags");
  AnyParts iov;
  int parts = iov.count;
  int in = fd.number;
  ExpectNumber(syscalls::read(fd.get(), bytes, count),
               CallOf(Libc::kRead, in, bytes, count));
  ExpectNumber(syscalls::write(fd.get(), bytes, count),
               CallOf(Libc::kWrite, in, bytes, count));
  ExpectNumber(syscalls::pread(fd.get(), bytes, count, offset),
               CallOf(Libc::kPread, in, bytes, count, offset));
  ExpectNumber(syscalls::pwrite(fd.get(), bytes, count, offset),
               CallOf(Libc::kPwrite, in, bytes, count, offset));
  ExpectNumber(syscalls::send(fd.get(), bytes, count, flags),
               CallOf(Libc::kSend, in, bytes, count, flags));
  ExpectNumber(syscalls::readv(fd.get(), iov.data(), parts),
               CallOf(Libc::kReadv, in, iov.data(), parts));
  ExpectNumber(syscalls::writev(fd.get(), iov.data(), parts),
               CallOf(Libc::kWritev, in, iov.data(), parts));
  ExpectNumber(syscalls::preadv(fd.get(), iov.data(), parts, offset),
               CallOf(Libc::kPreadv, in, iov.data(), parts, offset));
  ExpectNumber(syscalls::pwritev(fd.get(), iov.data(), parts, offset),
               CallOf(Libc::kPwritev, in, iov.data(), parts, offset));
  ExpectNumber(syscalls::preadv2(fd.get(), iov.both, offset, flags),
               CallOf(Libc::kPreadv2, in, iov.data(), 2, offset, flags));
  ExpectNumber(syscalls::pwritev2(fd.get(), iov.both, offset, flags),
               CallOf(Libc::kPwritev2, in, iov.data(), 2, offset, flags));
  ExpectNumber(syscalls::getdents64(fd.get(), bytes, count),
               CallOf(Libc::kGetdents64, in, bytes, count));
  ExpectNumber(syscalls::lseek(fd.get(), offset, flags),
               CallOf(Libc::kLseek, in, offset, flags));
  auto unsigned_flags = static_cast<unsigned int>(flags);
  ExpectNumber(syscalls::copy_file_range(fd.get(), offset, other.get(),
                                         other_offset, count, unsigned_flags),
               CallOf(Libc::kCopyFileRange, in, offset, other.number,
                      other_offset, count, flags));
  ExpectNumber(syscalls::readlinkat(fd.get(), path.view(), chars.data(), count),
               CallOf(Libc::kReadlinkat, in, path.text(), bytes, count));
  ExpectNumber(syscalls::fgetxattr(fd.get(), name.view(), bytes, count),
               CallOf(Libc::kFgetxattr, in, name.text(), bytes, count));
  ExpectNumber(syscalls::flistxattr(fd.get(), chars.data(), count),
               CallOf(Libc::kFlistxattr, in, bytes, count));
  ExpectNumber(syscalls::getxattr(path.view(), name.view(), bytes, count),
               CallOf(Libc::kGetxattr, path.text(), name.text(), bytes, count));
  ExpectNumber(syscalls::listxattr(path.view(), chars.data(), count),
               CallOf(Libc::kListxattr, path.text(), bytes, count));
}

PROOF(SyscallsProofTest, Descriptors) {
  AnyDescriptor fd("fd");
  AnyName path("path");
  int flags = AnyInt("flags");
  auto unsigned_flags = static_cast<unsigned int>(flags);
  mode_t mode = Any32("mode");
  uint32_t number = Any32("number");
  auto signed_number = static_cast<int>(number);
  ExpectDescriptor(syscalls::dup(fd.get()),
                   CallOf(Libc::kFcntl, fd.number, F_DUPFD_CLOEXEC, 0));
  ExpectDescriptor(syscalls::open(path.view(), flags, mode),
                   CallOf(Libc::kOpen, path.text(), flags | O_CLOEXEC, mode));
  ExpectDescriptor(
      syscalls::openat(fd.get(), path.view(), flags, mode),
      CallOf(Libc::kOpenat, fd.number, path.text(), flags | O_CLOEXEC, mode));
  ExpectDescriptor(
      syscalls::openat(DirFd::kCwd, path.view(), flags, mode),
      CallOf(Libc::kOpenat, AT_FDCWD, path.text(), flags | O_CLOEXEC, mode));
  ExpectDescriptor(syscalls::open_tree(fd.get(), path.view(), unsigned_flags),
                   CallOf(Libc::kOpenTree, fd.number, path.text(),
                          flags | OPEN_TREE_CLOEXEC));
  ExpectDescriptor(
      syscalls::fspick(fd.get(), path.view(), unsigned_flags),
      CallOf(Libc::kFspick, fd.number, path.text(), flags | FSPICK_CLOEXEC));
  ExpectDescriptor(syscalls::fsopen(path.view(), unsigned_flags),
                   CallOf(Libc::kFsopen, path.text(), flags | FSOPEN_CLOEXEC));
  ExpectDescriptor(
      syscalls::fsmount(fd.get(), unsigned_flags, number),
      CallOf(Libc::kFsmount, fd.number, flags | FSMOUNT_CLOEXEC, number));
  ExpectDescriptor(syscalls::pidfd_open(signed_number),
                   CallOf(Libc::kPidfdOpen, number, 0));
  ExpectDescriptor(syscalls::pidfd_getfd(fd.get(), signed_number),
                   CallOf(Libc::kPidfdGetfd, fd.number, number, 0));
  ExpectDescriptor(syscalls::inotify_init1(flags),
                   CallOf(Libc::kInotifyInit1, flags | O_CLOEXEC));
  ExpectDescriptor(
      syscalls::fanotify_init(unsigned_flags, number),
      CallOf(Libc::kFanotifyInit, flags | FAN_CLOEXEC, number | O_CLOEXEC));
  ExpectDescriptor(syscalls::eventfd(number),
                   CallOf(Libc::kEventfd, number, O_CLOEXEC | O_NONBLOCK));
}

PROOF(SyscallsProofTest, ChangesByDescriptor) {
  AnyDescriptor fd("fd");
  AnyName name("name");
  AnyName text("text");
  int number = AnyInt("number");
  uint32_t mode = Any32("mode");
  auto unsigned_flags = static_cast<unsigned int>(number);
  int64_t offset = AnyLong("offset");
  int64_t length = AnyLong("length");
  std::array<struct timespec, 2> times = {};
  uint64_t events = Any64("events");
  std::array<uint8_t, 2> value = {};
  ExpectDone(syscalls::fsync(fd.get()), CallOf(Libc::kFsync, fd.number));
  ExpectDone(syscalls::fdatasync(fd.get()),
             CallOf(Libc::kFdatasync, fd.number));
  ExpectDone(syscalls::syncfs(fd.get()), CallOf(Libc::kSyncfs, fd.number));
  ExpectDone(syscalls::fchdir(fd.get()), CallOf(Libc::kFchdir, fd.number));
  ExpectDone(syscalls::setns(fd.get(), number),
             CallOf(Libc::kSetns, fd.number, number));
  ExpectDone(syscalls::unshare(number), CallOf(Libc::kUnshare, number));
  ExpectDone(syscalls::fchmod(fd.get(), mode),
             CallOf(Libc::kFchmod, fd.number, mode));
  ExpectDone(syscalls::ftruncate(fd.get(), length),
             CallOf(Libc::kFtruncate, fd.number, length));
  ExpectDone(syscalls::futimens(fd.get(), times.data()),
             CallOf(Libc::kFutimens, fd.number, times.data()));
  ExpectDone(
      syscalls::sync_file_range(fd.get(), offset, length, unsigned_flags),
      CallOf(Libc::kSyncFileRange, fd.number, offset, length, number));
  ExpectDone(syscalls::fallocate(fd.get(), number, offset, length),
             CallOf(Libc::kFallocate, fd.number, number, offset, length));
  ExpectDone(syscalls::posix_fadvise(fd.get(), offset, length, number),
             CallOf(Libc::kPosixFadvise, fd.number, offset, length, number));
  ExpectDone(syscalls::fsetxattr(fd.get(), name.view(), value, number),
             CallOf(Libc::kFsetxattr, fd.number, name.text(), value.data(),
                    value.size(), number));
  ExpectDone(syscalls::fremovexattr(fd.get(), name.view()),
             CallOf(Libc::kFremovexattr, fd.number, name.text()));
  ExpectDone(syscalls::fsconfig(fd.get(), unsigned_flags, name.view()),
             CallOf(Libc::kFsconfig, fd.number, number, name.text(), 0, 0));
  ExpectDone(
      syscalls::fsconfig(fd.get(), unsigned_flags, name.view(), text.view()),
      CallOf(Libc::kFsconfig, fd.number, number, name.text(), text.text(), 0));
  ExpectDone(syscalls::fsconfig(fd.get(), unsigned_flags),
             CallOf(Libc::kFsconfig, fd.number, number, 0, 0, 0));
  ExpectDone(syscalls::eventfd_write(fd.get(), events),
             CallOf(Libc::kEventfdWrite, fd.number, events));
  ExpectDone(syscalls::inotify_rm_watch(fd.get(), number),
             CallOf(Libc::kInotifyRmWatch, fd.number, number));
  ExpectDone(syscalls::pidfd_send_signal(fd.get(), number),
             CallOf(Libc::kPidfdSendSignal, fd.number, number, 0, 0));
  ExpectDone(syscalls::fcntl<F_SETFL>(fd.get(), number),
             CallOf(Libc::kFcntl, fd.number, F_SETFL, number));
  ExpectDone(syscalls::fcntl<F_SETLEASE>(fd.get(), number),
             CallOf(Libc::kFcntl, fd.number, F_SETLEASE, number));
  ExpectDone(syscalls::fcntl<F_SETSIG>(fd.get(), number),
             CallOf(Libc::kFcntl, fd.number, F_SETSIG, number));
  ExpectDone(syscalls::fcntl<F_NOTIFY>(fd.get(), unsigned_flags),
             CallOf(Libc::kFcntl, fd.number, F_NOTIFY, number));
}

PROOF(SyscallsProofTest, ChangesByName) {
  AnyDescriptor fd("fd");
  AnyDescriptor other("other fd");
  AnyName path("path");
  AnyName name("name");
  int flags = AnyInt("flags");
  auto unsigned_flags = static_cast<unsigned int>(flags);
  uint32_t mode = Any32("mode");
  uint32_t owner = Any32("owner");
  uint32_t group = Any32("group");
  uint64_t number = Any64("number");
  std::array<struct timespec, 2> times = {};
  std::array<uint8_t, 2> value = {};
  char data = 0;
  int at = fd.number;
  int to = other.number;
  ExpectDone(syscalls::chroot(path.view()), CallOf(Libc::kChroot, path.text()));
  ExpectDone(syscalls::chdir(path.view()), CallOf(Libc::kChdir, path.text()));
  ExpectDone(syscalls::mkdir(path.view(), mode),
             CallOf(Libc::kMkdir, path.text(), mode));
  ExpectDone(syscalls::unlink(path.view()), CallOf(Libc::kUnlink, path.text()));
  ExpectDone(syscalls::rmdir(path.view()), CallOf(Libc::kRmdir, path.text()));
  ExpectDone(syscalls::chmod(path.view(), mode),
             CallOf(Libc::kChmod, path.text(), mode));
  ExpectDone(syscalls::truncate(path.view(), static_cast<off_t>(number)),
             CallOf(Libc::kTruncate, path.text(), number));
  ExpectDone(syscalls::umount2(path.view(), flags),
             CallOf(Libc::kUmount2, path.text(), flags));
  ExpectDone(syscalls::symlink(name.view(), path.view()),
             CallOf(Libc::kSymlink, name.text(), path.text()));
  ExpectDone(syscalls::rename(path.view(), name.view()),
             CallOf(Libc::kRename, path.text(), name.text()));
  ExpectDone(syscalls::faccessat(fd.get(), path.view(), flags, 1),
             CallOf(Libc::kFaccessat, at, path.text(), flags, 1));
  ExpectDone(syscalls::fchmodat(fd.get(), path.view(), mode, flags),
             CallOf(Libc::kFchmodat, at, path.text(), mode, flags));
  ExpectDone(syscalls::fchmodat2(fd.get(), path.view(), mode, flags),
             CallOf(Libc::kFchmodat2, at, path.text(), mode, flags));
  ExpectDone(syscalls::utimensat(fd.get(), path.view(), times.data(), flags),
             CallOf(Libc::kUtimensat, at, path.text(), times.data(), flags));
  ExpectDone(syscalls::unlinkat(fd.get(), path.view(), flags),
             CallOf(Libc::kUnlinkat, at, path.text(), flags));
  ExpectDone(syscalls::mkdirat(fd.get(), path.view(), mode),
             CallOf(Libc::kMkdirat, at, path.text(), mode));
  ExpectDone(syscalls::mknodat(fd.get(), path.view(), mode, number),
             CallOf(Libc::kMknodat, at, path.text(), mode, number));
  ExpectDone(syscalls::fchownat(fd.get(), path.view(), owner, group, flags),
             CallOf(Libc::kFchownat, at, path.text(), owner, group, flags));
  ExpectDone(syscalls::symlinkat(name.view(), fd.get(), path.view()),
             CallOf(Libc::kSymlinkat, name.text(), at, path.text()));
  ExpectDone(
      syscalls::linkat(fd.get(), path.view(), other.get(), name.view(), flags),
      CallOf(Libc::kLinkat, at, path.text(), to, name.text(), flags));
  ExpectDone(syscalls::renameat2(fd.get(), path.view(), other.get(),
                                 name.view(), unsigned_flags),
             CallOf(Libc::kRenameat2, at, path.text(), to, name.text(), flags));
  ExpectDone(syscalls::move_mount(fd.get(), path.view(), other.get(),
                                  name.view(), unsigned_flags),
             CallOf(Libc::kMoveMount, at, path.text(), to, name.text(), flags));
  ExpectDone(syscalls::setxattr(path.view(), name.view(), value, flags),
             CallOf(Libc::kSetxattr, path.text(), name.text(), value.data(),
                    value.size(), flags));
  ExpectDone(syscalls::removexattr(path.view(), name.view()),
             CallOf(Libc::kRemovexattr, path.text(), name.text()));
  ExpectDone(syscalls::mount("s", path.view(), "t", number, &data),
             CallOf(Libc::kMount, uint64_t{'s'}, path.text(), uint64_t{'t'},
                    number, &data));
  ExpectDone(syscalls::mount(nullptr, path.view(), nullptr, number, &data),
             CallOf(Libc::kMount, 0, path.text(), 0, number, &data));
  ExpectDone(syscalls::quotactl(flags, path.view(), 1, &data),
             CallOf(Libc::kQuotactl, flags, path.text(), 1, &data));
  ExpectDone(syscalls::quotactl(flags, std::nullopt, 1, &data),
             CallOf(Libc::kQuotactl, flags, 0, 1, &data));
  ExpectDone(syscalls::quotactl_fd(fd.get(), flags, 1,
                                   std::as_writable_bytes(std::span(value))),
             CallOf(Libc::kQuotactlFd, at, flags, 1, value.data()));
  ExpectDone(syscalls::fanotify_mark(fd.get(), unsigned_flags, number,
                                     other.get(), path.view()),
             CallOf(Libc::kFanotifyMark, at, flags, number, to, path.text()));
  ExpectDone(syscalls::fanotify_mark(fd.get(), unsigned_flags, number,
                                     DirFd::kCwd, std::nullopt),
             CallOf(Libc::kFanotifyMark, at, flags, number, AT_FDCWD, 0));
  struct mount_attr attributes = {};
  attributes.attr_set = number;
  attributes.attr_clr = ~number;
  ExpectDone(syscalls::mount_setattr(fd.get(), path.view(), unsigned_flags,
                                     attributes),
             CallOf(Libc::kMountSetattr, at, path.text(), flags, number,
                    ~number, sizeof(attributes)));
}

PROOF(SyscallsProofTest, Facts) {
  AnyDescriptor fd("fd");
  AnyName path("path");
  int flags = AnyInt("flags");
  uint32_t mask = Any32("mask");
  ExpectFilled(syscalls::stat(path.view()), CallOf(Libc::kStat, path.text()));
  ExpectFilled(syscalls::statfs(path.view()),
               CallOf(Libc::kStatfs, path.text()));
  ExpectFilled(syscalls::fstat(fd.get()), CallOf(Libc::kFstat, fd.number));
  ExpectFilled(syscalls::fstatfs(fd.get()), CallOf(Libc::kFstatfs, fd.number));
  ExpectFilled(syscalls::fstatvfs(fd.get()),
               CallOf(Libc::kFstatvfs, fd.number));
  ExpectFilled(syscalls::fstatat(fd.get(), path.view(), flags),
               CallOf(Libc::kFstatat, fd.number, path.text(), flags));
  ExpectFilled(syscalls::statx(fd.get(), path.view(), flags, mask),
               CallOf(Libc::kStatx, fd.number, path.text(), flags, mask));
  ExpectFilled(syscalls::clock_gettime(flags),
               CallOf(Libc::kClockGettime, flags));
  ExpectFilled(syscalls::getrlimit(flags), CallOf(Libc::kGetrlimit, flags));
  ExpectFilled(syscalls::uname(), CallOf(Libc::kUname));
  ExpectFilled(syscalls::eventfd_read(fd.get()),
               CallOf(Libc::kEventfdRead, fd.number));
}

// Nobody sets the bytes after its first two numbers, as ExpectFilled needs.
void ExpectLock(const absl::StatusOr<struct flock> &answer,
                const LibcCall &expected) {
  if (answer.ok()) {
    EXPECT_EQ(static_cast<uint64_t>(answer->l_start), g_libc.filled);
  }
  ExpectDone(answer.status(), expected);
}

PROOF(SyscallsProofTest, Locks) {
  AnyDescriptor fd("fd");
  int at = fd.number;
  struct flock lock = {.l_type = static_cast<int16_t>(AnyInt("type")),
                       .l_whence = static_cast<int16_t>(AnyInt("whence")),
                       .l_start = AnyLong("start"),
                       .l_len = AnyLong("length"),
                       .l_pid = AnyInt("process")};
  ExpectLock(syscalls::fcntl<F_GETLK>(fd.get(), lock),
             LockCallOf(at, F_GETLK, lock));
  ExpectLock(syscalls::fcntl<F_OFD_GETLK>(fd.get(), lock),
             LockCallOf(at, F_OFD_GETLK, lock));
  ExpectDone(syscalls::fcntl<F_SETLK>(fd.get(), lock),
             LockCallOf(at, F_SETLK, lock));
  ExpectDone(syscalls::fcntl<F_SETLKW>(fd.get(), lock),
             LockCallOf(at, F_SETLKW, lock));
  ExpectDone(syscalls::fcntl<F_OFD_SETLK>(fd.get(), lock),
             LockCallOf(at, F_OFD_SETLK, lock));
  ExpectDone(syscalls::fcntl<F_OFD_SETLKW>(fd.get(), lock),
             LockCallOf(at, F_OFD_SETLKW, lock));
}

PROOF(SyscallsProofTest, Waits) {
  AnyDescriptor fd("fd");
  int number = AnyInt("number");
  struct timespec time = {.tv_sec = AnyLong("seconds"),
                          .tv_nsec = AnyLong("nanoseconds")};
  ExpectDone(syscalls::nanosleep(time),
             CallOf(Libc::kNanosleep, time.tv_sec, time.tv_nsec, 0));
  struct rlimit limit = {.rlim_cur = Any64("soft"), .rlim_max = Any64("hard")};
  ExpectDone(syscalls::setrlimit(number, limit),
             CallOf(Libc::kSetrlimit, number, limit.rlim_cur, limit.rlim_max));
  sigset_t set = {};
  ExpectDone(syscalls::pthread_sigmask(number, set),
             CallOf(Libc::kPthreadSigmask, number, &set));
  ExpectFilled(syscalls::pthread_sigmask_old(number, set),
               CallOf(Libc::kPthreadSigmask, number, &set));
  ExpectDescriptor(syscalls::signalfd(set),
                   CallOf(Libc::kSignalfd, -1, &set, O_CLOEXEC));
}

PROOF(SyscallsProofTest, Poll) {
  AnyDescriptor fd("fd");
  int number = AnyInt("number");
  auto events = static_cast<int16_t>(number);
  auto ready = syscalls::poll(fd.get(), events, number);
  uint64_t told = ready.ok() ? static_cast<uint16_t>(*ready) : 0;
  ExpectAnswer(ready.status(), told == g_libc.filled,
               CallOf(Libc::kPoll, fd.number, int{events}, 0, 0, 1, number));

  std::array<syscalls::PollEntry, 2> entries = {
      {{.fd = fd.get(), .events = events},
       {.fd = std::nullopt, .events = events}}};
  absl::StatusOr<int> count = syscalls::poll(entries, absl::InfiniteDuration());
  constexpr int kShort = 16;
  uint32_t of_both = uint32_t{static_cast<uint16_t>(entries[0].revents)}
                         << kShort |
                     static_cast<uint16_t>(entries[1].revents);
  if (count.ok()) EXPECT_EQ(of_both, g_libc.filled);
  ExpectNumber(count, CallOf(Libc::kPoll, fd.number, int{events}, -1,
                             int{events}, 2, -1));
}

int ExpectedEnd(uint64_t number) { return static_cast<int>(number); }

PROOF(SyscallsProofTest, Pairs) {
  int domain = AnyInt("domain");
  int type = AnyInt("type");
  int protocol = AnyInt("protocol");
  uint64_t first = 0;
  uint64_t second = 0;
  bool ok = false;
  {
    absl::StatusOr<std::pair<FileDescriptor, FileDescriptor>> pair =
        syscalls::socketpair(domain, type, protocol);
    ExpectCall(pair.status(),
               CallOf(Libc::kSocketpair, domain, type | O_CLOEXEC, protocol));
    constexpr int kInt = 32;
    first = g_libc.filled >> kInt;
    second = static_cast<uint32_t>(g_libc.filled);
    ok = pair.ok();
    EXPECT_EQ(g_libc.closes, 0);
    if (ok) {
      pair->first = FileDescriptor();
      EXPECT_EQ(g_libc.closed, ExpectedEnd(first));
      pair->second = FileDescriptor();
      EXPECT_EQ(g_libc.closed, ExpectedEnd(second));
    }
  }
  EXPECT_EQ(g_libc.closes, ok ? 2 : 0);
}

PROOF(SyscallsProofTest, OfTheProcess) {
  AnyDescriptor fd("fd");
  AnyName path("path");
  int number = AnyInt("number");
  uint32_t real = Any32("real");
  uint32_t effective = Any32("effective");
  uint32_t saved = Any32("saved");
  uint64_t count = Any64("count");
  int64_t offset = AnyLong("offset");
  std::array<char, 2> bytes = {};
  unsigned char page = 0;
  ExpectDone(syscalls::setresuid(real, effective, saved),
             CallOf(Libc::kSetresuid, real, effective, saved));
  ExpectDone(syscalls::setresgid(real, effective, saved),
             CallOf(Libc::kSetresgid, real, effective, saved));
  ExpectDone(syscalls::setresuid_of_this_thread(real, effective, saved),
             CallOf(Libc::kSetresuidOfThread, real, effective, saved));
  ExpectDone(syscalls::setresgid_of_this_thread(real, effective, saved),
             CallOf(Libc::kSetresgidOfThread, real, effective, saved));
  constexpr uint32_t kMostOption = 64;
  int option = static_cast<int>(Any32UpTo("option", kMostOption));
  ExpectDone(syscalls::prctl<PR_CAPBSET_DROP>(option),
             CallOf(Libc::kPrctl, PR_CAPBSET_DROP, option, 0, 0, 0));
  ExpectDone(syscalls::prctl<PR_SET_PDEATHSIG>(option),
             CallOf(Libc::kPrctl, PR_SET_PDEATHSIG, option, 0, 0, 0));
  ExpectNumber(syscalls::setsid(), CallOf(Libc::kSetsid));
  ExpectNumber(syscalls::inotify_add_watch(fd.get(), path.view(), real),
               CallOf(Libc::kInotifyAddWatch, fd.number, path.text(), real));
  ExpectNumber(syscalls::fcntl<F_GETFD>(fd.get()),
               CallOf(Libc::kFcntl, fd.number, F_GETFD, 0));
  ExpectNumber(syscalls::fcntl<F_GETFL>(fd.get()),
               CallOf(Libc::kFcntl, fd.number, F_GETFL, 0));
  ExpectDone(syscalls::munmap(bytes.data(), count),
             CallOf(Libc::kMunmap, bytes.data(), count));
  ExpectDone(syscalls::msync(bytes.data(), count, number),
             CallOf(Libc::kMsync, bytes.data(), count, number));
  ExpectDone(syscalls::mincore(bytes.data(), count, &page),
             CallOf(Libc::kMincore, bytes.data(), count, &page));
  ExpectDone(syscalls::madvise(SpanOf(bytes.data(), count), number),
             CallOf(Libc::kMadvise, bytes.data(), count, number));
  int protection = AnyInt("protection");
  absl::StatusOr<void *> mapped =
      syscalls::mmap(bytes.data(), count, protection, number, fd.get(), offset);
  if (mapped.ok()) EXPECT_EQ(std::bit_cast<int64_t>(*mapped), g_libc.answer);
  ExpectDone(mapped.status(), CallOf(Libc::kMmap, bytes.data(), count,
                                     protection, number, fd.number, offset));
  ExpectNumber(syscalls::process_vm_readv(number, bytes, count),
               CallOf(Libc::kProcessVmReadv, number, bytes.data(), bytes.size(),
                      count, bytes.size(), 2));
  ExpectDone(syscalls::sigaction(number, SIG_IGN),
             CallOf(Libc::kSigaction, number, 1, 0, 0));
  absl::StatusOr<syscalls::SignalHandler> handler =
      syscalls::sigaction_handler(number);
  if (handler.ok()) {
    EXPECT_EQ(std::bit_cast<uint64_t>(*handler), g_libc.filled);
  }
  ExpectDone(handler.status(), CallOf(Libc::kSigaction, number));
}

PROOF(SyscallsProofTest, OpenedByOthers) {
  AnyDescriptor fd("fd");
  AnyName path("path");
  int flags = AnyInt("flags");
  uint64_t number = Any64("number");
  ExpectDescriptor(
      syscalls::openat2(fd.get(), path.view(), flags, number),
      CallOf(Libc::kOpenat2, fd.number, path.text(), int64_t{flags | O_CLOEXEC},
             0, number, sizeof(struct open_how)));
  struct file_handle handle = {};
  int mount_id = 0;
  ExpectDescriptor(
      syscalls::open_by_handle_at(fd.get(), handle, flags),
      CallOf(Libc::kOpenByHandleAt, fd.number, &handle, flags | O_CLOEXEC));
  absl::Status status = syscalls::name_to_handle_at(fd.get(), path.view(),
                                                    handle, mount_id, flags);
  if ((flags & syscalls::kHandleUniqueMountId) != 0) {
    EXPECT_EQ(g_libc.calls, 0);
    EXPECT_EQ(StatusToErrno(status), EINVAL);
  } else {
    ExpectDone(status, CallOf(Libc::kNameToHandleAt, fd.number, path.text(),
                              &handle, &mount_id, flags));
  }
  // Those of ioctl_requests.h that take no argument.
  for (uint64_t request :
       {uint64_t{BTRFS_IOC_SYNC}, uint64_t{LOOP_CTL_GET_FREE},
        uint64_t{NS_GET_PARENT}, uint64_t{RNDRESEEDCRNG}}) {
    ExpectDescriptor(syscalls::ioctl_new_descriptor(fd.get(), request, "it"),
                     CallOf(Libc::kIoctl, fd.number, request));
  }
  std::string pattern("p");
  absl::StatusOr<FileDescriptor> made = syscalls::mkstemp(pattern);
  char name = g_libc.error == 0 ? 'd' : 'p';
  EXPECT_EQ(pattern.front(), name);
  ExpectDescriptor(std::move(made),
                   CallOf(Libc::kMkostemp, uint64_t{'p'}, O_CLOEXEC));

  absl::StatusOr<uint32_t> superblock = syscalls::statmount_sb_flags(number);
  if (superblock.ok()) {
    EXPECT_EQ(*superblock, g_libc.superblock);
  }
  ExpectDone(superblock.status(),
             CallOf(Libc::kStatmount, MNT_ID_REQ_SIZE_VER0, number,
                    uint64_t{STATMOUNT_SB_BASIC}, sizeof(struct statmount), 0));
  absl::StatusOr<uint64_t> mount = syscalls::statmount_mnt_attr(number);
  if (mount.ok()) EXPECT_EQ(*mount, g_libc.filled);
  ExpectDone(mount.status(), CallOf(Libc::kStatmount, MNT_ID_REQ_SIZE_VER0,
                                    number, uint64_t{STATMOUNT_MNT_BASIC},
                                    sizeof(struct statmount), 0));
}

// The text of one letter that the C library made, or of none.
std::string LetterMade() {
  if (g_libc.filled == 0) return "";
  std::string made(1, static_cast<char>(g_libc.filled));
  return made;
}

PROOF(SyscallsProofTest, Texts) {
  AnyName path("path");
  constexpr int kByte = 8;
  ExpectText(syscalls::mkdtemp("pq"), "dq",
             CallOf(Libc::kMkdtemp, uint64_t{'p'} | uint64_t{'q'} << kByte));
  absl::StatusOr<std::string> here = syscalls::getcwd();
  ExpectText(here, LetterMade(), CallOf(Libc::kGetcwd, 0, 0));
  absl::StatusOr<std::string> real = syscalls::realpath(path.view());
  ExpectText(real, LetterMade(), CallOf(Libc::kRealpath, path.text(), 0));
  absl::StatusOr<std::string> target = syscalls::readlink(path.view());
  size_t size = g_libc.error == 0 ? static_cast<size_t>(g_libc.answer) : 0;
  ExpectText(target, std::string_view("ab").substr(0, size),
             CallOf(Libc::kReadlink, path.text(), uint64_t{PATH_MAX}));
}

PROOF(SyscallsProofTest, Messages) {
  AnyDescriptor fd("fd");
  std::array<std::byte, 2> bytes = {};
  int first = 0;
  int second = 0;
  uint32_t received = 0;
  {
    absl::StatusOr<syscalls::ReceivedMessage> message =
        syscalls::recvmsg(fd.get(), bytes, 1);
    EXPECT_EQ(g_libc.calls, 1);
    LibcCall expected = CallOf(Libc::kRecvmsg, fd.number, bytes.data(),
                               bytes.size(), 1, MSG_CMSG_CLOEXEC);
    EXPECT_TRUE(g_libc.last.function == expected.function);
    for (size_t i = 0; i < kMostArguments; ++i) {
      EXPECT_EQ(g_libc.last.arguments[i], expected.arguments[i]);
    }
    received = g_libc.received;
    constexpr int kInt = 32;
    first =
        static_cast<int>(received == 2 ? g_libc.filled >> kInt : g_libc.filled);
    second = static_cast<int>(g_libc.filled);
    SOMETIMES(message.ok());
    SOMETIMES(!message.ok());
    if (g_libc.error != 0) {
      EXPECT_EQ(StatusToErrno(message.status()), g_libc.error);
    } else if (g_libc.cut || received > 1) {
      EXPECT_TRUE(absl::IsDataLoss(message.status()));
    } else {
      EXPECT_TRUE(message.ok());
    }
    if (message.ok()) {
      EXPECT_EQ(static_cast<int64_t>(message->size), g_libc.answer);
      EXPECT_EQ(message->fds.size(), received);
      EXPECT_EQ(g_libc.closes, 0);
    }
  }
  // Each that came is closed once, whether it was handed on or not.
  EXPECT_EQ(g_libc.closes, static_cast<int>(received));
  if (received == 1) EXPECT_EQ(g_libc.closed, first);
  if (received == 2) {
    EXPECT_TRUE((g_libc.closed == first && g_libc.closed_before == second) ||
                (g_libc.closed == second && g_libc.closed_before == first));
  }
}

PROOF(SyscallsProofTest, Sent) {
  AnyDescriptor fd("fd");
  AnyDescriptor one("one");
  AnyDescriptor other("other");
  std::array<const std::byte, 2> bytes = {};
  std::array<const FileDescriptor *, 2> both = {&one.get(), &other.get()};
  constexpr int kInt = 32;
  for (size_t count = 0; count <= both.size(); ++count) {
    uint64_t sent = 0;
    if (count > 0) sent = AsNumber(one.number);
    if (count > 1) sent = sent << kInt | AsNumber(other.number);
    ExpectNumber(
        syscalls::sendmsg(fd.get(), bytes, std::span(both).first(count)),
        CallOf(Libc::kSendmsg, fd.number, bytes.data(), bytes.size(), 1, sent,
               MSG_NOSIGNAL));
  }
}

PROOF(SyscallsProofTest, Signals) {
  AnyDescriptor fd("fd");
  g_libc.reads = true;
  absl::StatusOr<int> signal = syscalls::signalfd_read(fd.get());
  EXPECT_EQ(g_libc.calls, 1);
  EXPECT_EQ(g_libc.last.arguments[0], AsNumber(fd.number));
  constexpr size_t kWhole = 128;
  EXPECT_EQ(g_libc.last.arguments[2], kWhole);
  SOMETIMES(signal.ok());
  SOMETIMES(!signal.ok());
  if (g_libc.error != 0) {
    EXPECT_EQ(StatusToErrno(signal.status()), g_libc.error);
  } else {
    // A part of a signal is none.
    bool whole = g_libc.answer == int64_t{kWhole};
    EXPECT_EQ(signal.ok(), whole);
  }
  if (signal.ok()) EXPECT_EQ(AsNumber(*signal), g_libc.filled);
}

PROOF(SyscallsProofTest, Close) {
  AnyDescriptor fd("fd");
  absl::StatusOr<FileDescriptor> opened = syscalls::dup(fd.get());
  if (g_libc.error != 0) return;
  absl::Status closed = syscalls::close(*std::move(opened));
  EXPECT_EQ(g_libc.closes, 1);
  EXPECT_EQ(g_libc.closed, g_libc.answer);
  EXPECT_EQ(StatusToErrno(closed), g_libc.close_error);
  SOMETIMES(closed.ok());
  SOMETIMES(!closed.ok());
}

}  // namespace
}  // namespace bedrock
