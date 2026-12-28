// Known-good input of errno_in_coroutine.query: errno where the call that set
// it is.
#include <unistd.h>

#include <cerrno>

#include "absl/log/log.h"
#include "bedrock/blocking.h"
#include "tools/style_matchers/testonly/coroutines.h"

namespace dcfs {

int SyncOrErrno(int fd) {
  if (fsync(fd) == 0) return 0;
  PLOG(ERROR) << "fsync";
  return errno;
}

co::Task Waits(int fd) {
  int first = co_await co::Blocking([&] { return fsync(fd) == 0 ? 0 : errno; });
  int second = bedrock::BlockOnPurpose(
      "a test", [&] { return fsync(fd) == 0 ? 0 : errno; });
  LOG(INFO) << "both";
  co_return first + second + SyncOrErrno(fd);
}

}  // namespace dcfs
