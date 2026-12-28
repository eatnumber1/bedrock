// Known-bad input of errno_in_coroutine.query: errno in the body of a
// coroutine.
#include <cerrno>

#include "absl/log/check.h"
#include "absl/log/log.h"
#include "tools/style_matchers/testonly/coroutines.h"

namespace dcfs {

co::Task Work();

co::Task Reads() {  // HIT
  co_await Work();
  int code = errno;
  co_return code;
}

co::Task Sets() {  // HIT
  errno = 0;
  co_return 0;
}

co::Task ReadsInALambda() {  // HIT
  auto later = [] { return errno; };
  co_return later();
}

co::Task LogsErrno(bool failed) {
  PLOG(ERROR) << "failed";  // HIT
  PLOG_IF(ERROR, failed) << "failed";  // HIT
  PCHECK(!failed);  // HIT
  co_return 0;
}

}  // namespace dcfs
