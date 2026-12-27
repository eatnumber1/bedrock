// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// A process that runs a program, as the stand-ins for the C library's calls
// (process_stubs.cc) see it, for the proofs of bedrock/subprocess.cc. They
// check on the way what a call may be given at that point, and keep what the
// proofs look at when it is over.
#ifndef BEDROCK_SYSCALLS_PROOF_PROCESSES_H_
#define BEDROCK_SYSCALLS_PROOF_PROCESSES_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "absl/base/nullability.h"
#include "absl/functional/function_ref.h"

namespace bedrock {

inline constexpr int kChildPid = 77;
inline constexpr int kCallerPid = 76;
inline constexpr uint32_t kChildUid = 1001;
inline constexpr uint32_t kChildGid = 1002;
// A signalfd, which the test's caller owns.
inline constexpr int kSignalFd = 9;
// The first descriptor that a call makes; the others follow it.
inline constexpr int kFirstDescriptor = 10;
inline constexpr size_t kMostDescriptors = 6;
inline constexpr size_t kMostOutput = 8;

// What a child's three first descriptors are, or -1 for the caller's.
struct ChildStreams {
  int input = -1;
  int output = -1;
  int error = -1;
};

// The steps of a child to another user, in their order.
enum class IdentityStep : uint8_t {
  kNone,
  kGroups,
  kGroup,
  kUser,
  kEndsWithCaller,
  kCallerIsThere,
};

// What a test checks of the child, where it becomes the program, and where it
// ends with a status.
struct ChildChecks {
  absl::FunctionRef<void()> runs;
  absl::FunctionRef<void(int status)> ends;
};

struct Processes {
  // What the test sets.
  std::string_view input;
  int most_polls = 0;
  int most_reads = 0;
  int most_waits = 1;
  int most_bytes = 2;         // of a read of the output, 1 or 2
  bool wait_fails = false;    // it may
  bool signals_fail = false;  // to be read or sent on: each may
  bool closes_fail = false;
  bool polls_fail = false;  // or are cut short: each may
  bool child = false;       // fork(2) returns in the child
  // The parent's ends of its two pairs with the child, or -1 for none.
  int input_end = -1;
  int output_end = -1;
  const ChildChecks *absl_nullable checks = nullptr;  // of the child

  // Each descriptor that was made, and whether it is open; and how many are.
  std::array<bool, kMostDescriptors> open = {};
  size_t made = 0;
  int left_open = 0;
  // Which are the child's ends of a pair, and which its parent's.
  std::array<bool, kMostDescriptors> childs_end = {};
  std::array<bool, kMostDescriptors> stream = {};

  // The errno of the call whose failure is the run's, or 0.
  int failure = 0;
  bool forked = false;  // in the child too
  bool waited = false;  // or can no longer be waited for
  int wait_status = 0;
  // Whether a child that cannot be watched is to be killed, and was.
  bool to_kill = false;
  bool killed = false;

  int polls = 0;
  int reads = 0;
  int waits = 0;
  size_t sent = 0;
  bool child_reads_no_more = false;
  std::array<char, kMostOutput> output = {};
  size_t output_size = 0;
  bool output_ended = false;

  // The last signal that was read, and how many are not yet sent on.
  int signal = 0;
  int signals = 0;
  int sent_on = 0;

  // In the child: what it has, and what failed.
  ChildStreams streams;
  bool not_redirected = false;
  bool refused = false;
  bool entered = false;
  bool unblocked = false;
  IdentityStep identity = IdentityStep::kNone;
};

extern Processes g_processes;

}  // namespace bedrock

#endif  // BEDROCK_SYSCALLS_PROOF_PROCESSES_H_
