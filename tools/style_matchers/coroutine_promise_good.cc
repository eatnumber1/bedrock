// Known-good input of coroutine_promise.query: coroutines of a library, and
// types that only name what a promise has.
#include "tools/style_matchers/testonly/coroutines.h"

namespace dcfs {

co::Task Coroutine(int fd) { co_return co_await co::syscalls::read(fd); }

using Promise = co::Task::promise_type;

struct Ready {
  bool ready() const { return true; }
};

}  // namespace dcfs
