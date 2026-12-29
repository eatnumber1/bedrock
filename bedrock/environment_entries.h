// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// environ(7), read under the mutex that every use of the environment holds.
//
// A library of its own, apart from the wrappers of getenv(3) and its kind
// (syscalls_environment.h): RunProgram hands the environment on to a child, and
// a program that may read no variable itself links that and no getenv(3).
#ifndef BEDROCK_ENVIRONMENT_ENTRIES_H_
#define BEDROCK_ENVIRONMENT_ENTRIES_H_

#include <string>
#include <vector>

#include "absl/synchronization/mutex.h"

namespace bedrock {

// glibc lets no thread read the environment while another changes it, so every
// use of it holds this mutex. It holds off only its own users: code that calls
// setenv(3) or getenv(3) itself is not held off.
absl::Mutex &EnvironmentMutex();

// Every entry of the environment as it stands, `NAME=value`; none after
// clearenv(3). A child of a fork(2) of a process with more threads may not call
// it before its exec (another thread may have held the mutex).
std::vector<std::string> EnvironmentEntries();

}  // namespace bedrock

#endif  // BEDROCK_ENVIRONMENT_ENTRIES_H_
