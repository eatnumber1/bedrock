// Known-good input of coroutine_reference.query: coroutines that have ended
// before what they refer to goes.
#include "tools/style_matchers/testonly/coroutines.h"

namespace dcfs {

co::Task TakesAValue(int fd) { co_return co_await co::syscalls::read(fd); }

co::Task TakesAPointer(const int *fd) {
  co_return co_await co::syscalls::read(*fd);
}

co::Bound<int> IsWaitedFor(const int &fd) {
  co_return co_await co::syscalls::read(fd);
}

template <typename T>
co::Bound<T> IsWaitedForInATemplate(const T &fd) {
  co_return co_await co::syscalls::read(fd);
}

int NoCoroutine(const int &fd) { return fd; }

co::Start StartsWithoutNew(const int &fd) {
  return co::Start(IsWaitedForInATemplate(fd));
}

void KeepsInAVariable(const int &fd) {
  const co::Bound<int> read = IsWaitedFor(fd);
  static_cast<void>(read);
}

// It is made elsewhere, and only named here.
struct Points {
  co::Bound<int> *read = nullptr;
};

int *NewOfAnother() { return new int(1); }

}  // namespace dcfs
