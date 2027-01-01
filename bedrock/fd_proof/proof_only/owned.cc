// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What owned.txt proves of a FileDescriptor: that it closes the descriptor
// that it owns, once, unless another owns it by then.
#include <sys/epoll.h>

#include <utility>

#include "absl/base/nullability.h"
#include "bedrock/fd.h"
#include "bedrock/fd_raw.h"

namespace {

using bedrock::BorrowedFd;
using bedrock::FdAccess;
using bedrock::FileDescriptor;

// A new descriptor, or -1.
FileDescriptor Opened() { return FdAccess::Wrap(epoll_create1(0)); }

}  // namespace

// The names that owned.txt has.
extern "C" {
// These have no body. This one needs `fd` to be open still, if it is one.
void use(int fd);
// Whoever calls this says that `fd` is open on purpose.
void is_left_open(int fd);

bool ReturnsItsLog(const void *absl_nonnull log, const void *absl_nonnull what,
                   const void *absl_nullable returned);
bool TheDestructorCloses();
bool CloseCloses();
bool AMoveHasOneOwner();
bool AMoveAssignmentClosesWhatWasThere();
bool AMoveToItselfDoesNothing();
bool ReleaseLeavesItToTheCaller();
bool LeakLeavesItOpen();
bool ABorrowedOneIsNotClosed();
}

namespace {

void Use(const FileDescriptor &fd) { use(FdAccess::Get(fd)); }

}  // namespace

bool ReturnsItsLog(const void *absl_nonnull log,
                   const void *absl_nonnull /*what*/,
                   const void *absl_nullable returned) {
  return returned == log;
}

bool TheDestructorCloses() {
  FileDescriptor fd = Opened();
  Use(fd);
  return true;
}

bool CloseCloses() {
  FileDescriptor fd = Opened();
  Use(fd);
  if (!fd.Close().ok()) return !fd.valid();
  // And no more, if there is another call of it.
  if (!fd.Close().ok()) return false;
  return !fd.valid();
}

bool AMoveHasOneOwner() {
  FileDescriptor from = Opened();
  FileDescriptor to = std::move(from);
  Use(to);
  // NOLINTNEXTLINE(bugprone-use-after-move): it says that it has none.
  return !from.valid();
}

bool AMoveAssignmentClosesWhatWasThere() {
  FileDescriptor from = Opened();
  FileDescriptor to = Opened();
  to = std::move(from);
  Use(to);
  // NOLINTNEXTLINE(bugprone-use-after-move): it says that it has none.
  return !from.valid();
}

bool AMoveToItselfDoesNothing() {
  int number = epoll_create1(0);
  FileDescriptor fd = FdAccess::Wrap(number);
  FileDescriptor &same = fd;
  fd = std::move(same);
  Use(fd);
  return FdAccess::Get(fd) == number;
}

bool ReleaseLeavesItToTheCaller() {
  FileDescriptor fd = Opened();
  int number = FdAccess::Release(std::move(fd));
  FileDescriptor owned_again = FdAccess::Wrap(number);
  Use(owned_again);
  // NOLINTNEXTLINE(bugprone-use-after-move): it says that it has none.
  return !fd.valid();
}

bool LeakLeavesItOpen() {
  int number = epoll_create1(0);
  FileDescriptor fd = FdAccess::Wrap(number);
  std::move(fd).Leak();
  is_left_open(number);
  return true;
}

bool ABorrowedOneIsNotClosed() {
  FileDescriptor fd = Opened();
  {
    BorrowedFd borrowed(FdAccess::Get(fd));
    Use(borrowed.get());
  }
  Use(fd);
  return true;
}
