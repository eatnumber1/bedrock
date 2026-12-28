// Known-bad input of log_sink_outside_main.query: a library that says where the
// log of its program goes.
#include "absl/log/initialize.h"
#include "absl/log/log_sink.h"
#include "absl/log/log_sink_registry.h"
#include "bedrock/background_log.h"
#include "bedrock/fd.h"

namespace dcfs {

void Install(absl::LogSink &sink, const bedrock::FileDescriptor &to) {
  absl::InitializeLog();                                  // HIT
  absl::AddLogSink(&sink);                                // HIT
  bool started = bedrock::BackgroundLog::Start(to).ok();  // HIT
  if (!started) absl::RemoveLogSink(&sink);
}

}  // namespace dcfs
