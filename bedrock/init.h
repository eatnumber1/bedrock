// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_INIT_H_
#define BEDROCK_INIT_H_

#include <span>

#include "absl/base/nullability.h"

namespace bedrock {

// What every main() does first. Gives the arguments back, with their number,
// and parses none.
//
// LOG works from here on. A failed CHECK, and a signal that says that the
// program is wrong (SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT, SIGTRAP), write
// where it was to standard error, a line in each write(2) for a signal, and end
// the program as they did before. That takes 3 seconds at most: a hang guard
// (docs/rules/style/no-timers.md). Of a stack that is used up only the first
// thread's gives a trace. With a sanitizer its own reports stay.
std::span<char *absl_nonnull> Init(int argc,
                                   char *absl_nonnull *absl_nonnull argv);

}  // namespace bedrock

#endif  // BEDROCK_INIT_H_
