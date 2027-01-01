// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_STACK_UNWINDER_H_
#define BEDROCK_STACK_UNWINDER_H_

namespace bedrock {

// Makes Abseil's stack traces, of a failed CHECK and of its failure signal
// handler, follow the unwind tables (.eh_frame), as gdb does, and not the frame
// pointers, which a program built with -fomit-frame-pointer has none of.
// bedrock::Init (init.h) calls it. bedrock/stack_unwinder.md says what a trace
// does in a crash, and how to name the addresses of a stripped program.
void UnwindStacksByTables();

}  // namespace bedrock

#endif  // BEDROCK_STACK_UNWINDER_H_
