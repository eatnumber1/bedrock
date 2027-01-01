// Known-good input of log_sink_outside_main.query: the program's own file, and
// what its main calls first.
#include <unistd.h>

#include "absl/log/initialize.h"
#include "bedrock/background_log.h"
#include "bedrock/fd.h"

namespace bedrock {
void Init();
void Init() { absl::InitializeLog(); }
}  // namespace bedrock

int main() {
  absl::InitializeLog();
  bedrock::BorrowedFd err(STDERR_FILENO);
  return bedrock::BackgroundLog::Start(err.get()).ok() ? 0 : 1;
}
