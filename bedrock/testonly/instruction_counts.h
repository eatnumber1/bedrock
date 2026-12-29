// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Holds the instructions that a program runs for each of its operations to
// numbers in a file, in an instruction_counts_test (instruction_counts_test.bzl
// has an example). callgrind counts them: the same binary gives the same
// numbers on every machine.
#ifndef BEDROCK_TESTONLY_INSTRUCTION_COUNTS_H_
#define BEDROCK_TESTONLY_INSTRUCTION_COUNTS_H_

#include <span>
#include <string_view>

#include "absl/functional/function_ref.h"
#include "bedrock/testonly/instruction_pins.h"

namespace bedrock {

struct CountedOperations {
  // Each of letters, digits and `_`. In the order of the pins file.
  std::span<const std::string_view> names;
  CountedCode code;
  // Whether the pins file has how often each asks for memory from the heap.
  bool allocations = true;
  // Those of `names` that count with CountHeld.
  std::span<const std::string_view> held = {};
};

// Counts the instructions and the system calls of `counted`, and nothing else
// that the process does.
// Within ExpectPinnedInstructions's `run`, once.
void CountInstructions(std::string_view operation,
                       absl::FunctionRef<void()> counted);

// As CountInstructions, for a `counted` that leaves something behind: counts
// the bytes of the heap that it holds then, too, with what malloc adds to each
// block. malloc keeps no blocks of its own for each thread here: it takes them
// for held when they are free. So the instructions of `operation`, which has to
// be in CountedOperations::held, are a little more than they would be.
void CountHeld(std::string_view operation, absl::FunctionRef<void()> counted);

// Fails the test unless each operation runs as many instructions as the pins
// file says, to kInstructionPolicyPercent, and makes just the calls that it
// says. The failure says how to correct the file.
//
// It is all that a test does. valgrind runs the test again for each operation,
// and there this calls `run` with it: so `run` gets the state that the
// operation needs, and passes what to count to CountInstructions. Each
// operation has a process of its own, because what ran before changes the
// lists of malloc, and so the numbers.
void ExpectPinnedInstructions(const CountedOperations &operations,
                              absl::FunctionRef<void(std::string_view)> run);

}  // namespace bedrock

#endif  // BEDROCK_TESTONLY_INSTRUCTION_COUNTS_H_
