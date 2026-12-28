// Known-bad input of awaits_in_log.query: a coroutine that waits in the middle
// of a log statement.
#include "absl/log/check.h"
#include "absl/log/log.h"
#include "tools/style_matchers/testonly/coroutines.h"

namespace dcfs {

co::Task Work();

co::Task Logs(bool failed) {
  LOG(INFO) << co_await Work();                           // HIT
  LOG(INFO) << "one " << 1 + co_await Work() << " more";  // HIT
  LOG_IF(ERROR, failed) << co_await Work();               // HIT
  VLOG(1) << co_await Work();                             // HIT
  PLOG(ERROR) << co_await Work();                         // HIT
  CHECK(!failed) << co_await Work();                      // HIT
  CHECK_EQ(1, 1) << co_await Work();                      // HIT
  co_return 0;
}

}  // namespace dcfs
