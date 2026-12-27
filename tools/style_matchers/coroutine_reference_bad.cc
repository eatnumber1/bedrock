// Known-bad input of coroutine_reference.query: coroutines whose references may
// be gone when they go on.
#include "tools/style_matchers/testonly/coroutines.h"

namespace dcfs {

co::Task TakesAReference(const int &fd) {  // HIT
  co_return co_await co::syscalls::read(fd);
}

co::Task TakesATemporary(int &&fd) {  // HIT
  co_return co_await co::syscalls::read(fd);
}

template <typename T>
co::Task TakesOneOfATemplate(const T &fd) {  // HIT
  co_return co_await co::syscalls::read(fd);
}

using Reference = const int &;

co::Task TakesAnAlias(Reference fd) {  // HIT
  co_return co_await co::syscalls::read(fd);
}

co::Task CallsALambda(int fd) {
  auto read = [](const int &from) -> co::Task {  // HIT
    co_return co_await co::syscalls::read(from);
  };
  co_return co_await read(fd);
}

co::Bound<int> Read(const int &fd) {
  co_return co_await co::syscalls::read(fd);
}

using Renamed = co::Bound<int>;

struct Keeps {
  explicit Keeps(const int &fd) : read(Read(fd)) {}
  co::Bound<int> read;  // HIT
};

struct KeepsByAnotherName {
  Renamed read;  // HIT
};

const co::Bound<int> *KeepsInAStatic(const int &fd) {
  static co::Bound<int> read = Read(fd);  // HIT
  return &read;
}

const co::Bound<int> *KeepsInAThreadLocal(const int &fd) {
  thread_local co::Bound<int> read = Read(fd);  // HIT
  return &read;
}

// Declared only: what matters is how long it lives.
extern co::Bound<int> kept_by_the_program;  // HIT

co::Bound<int> *MakesWithNew(const int &fd) {
  return new co::Bound<int>(Read(fd));  // HIT
}

co::Start *StartsWithNew(const int &fd) {
  return new co::Start(Read(fd));  // HIT
}

}  // namespace dcfs
