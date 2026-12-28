// Known-good input of log_sink_outside_main.query: a test may add a sink.
#include "absl/log/log_sink.h"
#include "absl/log/log_sink_registry.h"

void TestsMayAdd(absl::LogSink &sink) { absl::AddLogSink(&sink); }
