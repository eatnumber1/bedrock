// Known-good input of awaits_in_log.query: what is waited for before the
// message exists.
#include "absl/log/check.h"
#include "absl/log/log.h"
#include "tools/style_matchers/testonly/coroutines.h"

namespace dcfs {

co::Task Work();

int Run(co::Task task);

void LogsWhatACoroutineGives() {
  LOG(INFO) << Run([]() -> co::Task { co_return co_await Work(); }());
}

co::Task Logs() {
  int done = co_await Work();
  LOG(INFO) << done;
  LOG_IF(ERROR, co_await Work() != 0) << "failed";
  CHECK(co_await Work() == 0) << "failed";
  CHECK_EQ(co_await Work(), 0) << "failed";
  if (done == 0) co_await Work();
  co_return done;
}

}  // namespace dcfs
