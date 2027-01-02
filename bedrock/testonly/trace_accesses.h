// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_TESTONLY_TRACE_ACCESSES_H_
#define BEDROCK_TESTONLY_TRACE_ACCESSES_H_

namespace bedrock {

// From here on `@valgrind//:libexec/valgrind/lackey-amd64-linux` writes each
// load and store of every thread into valgrind's log, or no longer. It starts
// with none, as a line takes longer than what it is about. It has to run with
// --trace-mem=yes. Without valgrind this does nothing.
void TraceAccesses(bool on);

}  // namespace bedrock

#endif  // BEDROCK_TESTONLY_TRACE_ACCESSES_H_
