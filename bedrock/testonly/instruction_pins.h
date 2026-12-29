// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The numbers of an instruction_counts_test: what callgrind's dumps say, what
// the pins file says, and the verdict between them. An operation's number is
// the instructions of the library's entry with all that it calls (Abseil and
// libc too), and none of the test's own code. One binary always has the same,
// so the 1% is no tolerance for noise: it lets a change pass that hardly costs
// anything. The system calls that it makes on the way are pinned too, each kind
// exactly.
#ifndef BEDROCK_TESTONLY_INSTRUCTION_PINS_H_
#define BEDROCK_TESTONLY_INSTRUCTION_PINS_H_

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/container/btree_map.h"
#include "absl/status/statusor.h"

namespace bedrock {

// A change of more than this percentage of the pin, up or down, fails the
// operation: up is a cost to explain, down is a gain to keep.
inline constexpr uint64_t kInstructionPolicyPercent = 1;

// How many functions of an operation (the most instructions of their own)
// the pins file keeps, to say what moved.
inline constexpr size_t kPinnedFunctionCount = 20;

// How many bytes of a function's name a row or a report has; a longer name is
// cut there and ends in "...". The rows are for a reader, and a visitor's
// mangled name, thousands of characters, changes with every handler. chosen:
// two lines of a wide terminal.
inline constexpr size_t kPinnedNameBytes = 200;

// What a program did how often, by its name. A system call has the kernel's
// name of it.
using ExactCounts = absl::btree_map<std::string, uint64_t>;
// Among them, how often it had memory from the heap, and how many bytes of it
// it still had at the end.
inline constexpr std::string_view kAllocations = "allocations";
inline constexpr std::string_view kHeldBytes = "held_bytes";

// One dump of callgrind (`CALLGRIND_DUMP_STATS_AT(name)`): one operation.
struct OperationProfile {
  std::string name;
  // The instructions of the calls into the request loop, with their callees,
  // less `test_code`.
  uint64_t served = 0;
  // The part of those calls that is the test's own code running inside the
  // loop: its hooks (with what they call) and the trampolines of its wrapped
  // calls.
  uint64_t test_code = 0;
  // Every instruction of the dump, the test's own code outside the loop
  // included.
  uint64_t total = 0;
  // Instructions of each function's own code, by demangled name, less the
  // test's own functions.
  absl::btree_map<std::string, uint64_t> self;
  // Test-only functions the loop reached that are none of the known hooks or
  // trampolines: test code that is not accounted for, which fails the test.
  std::vector<std::string> unexpected;
  // The calls that got memory from the heap, of all that is in the dump.
  uint64_t allocations = 0;
  // Of all that is counted, of the test's own code too. The dump does not say
  // them: SystemCallsInLog has the system calls.
  ExactCounts exact = {};
};

// Which functions of a dump are the test's own, by the prefix of their
// demangled names.
struct CountedCode {
  // The function whose calls are the operation: they are `served`. A dump
  // without one is refused.
  std::string_view loop_entry;
  // Every function that is test code (hooks, wrappers, fixtures).
  std::span<const std::string_view> test_only;
  // Test code that calls the real function it wraps: only its own
  // instructions are the test's.
  std::span<const std::string_view> trampolines;
  // Test code that may run inside the loop, hooks the production code calls:
  // all of their instructions, and those of what they call, are the test's.
  std::span<const std::string_view> hooks;
};

// Reads a callgrind output file written with `--compress-strings=no
// --compress-pos=no`. The name is the dump's `desc: Trigger: Client Request:`.
absl::StatusOr<OperationProfile> ParseCallgrindDump(std::string_view dump,
                                                    const CountedCode &code);

// Counts the system calls that valgrind's log has (`--trace-syscalls=yes`),
// those of every thread and of a forked child. Left out are the calls that a
// program makes only under valgrind, which hides the vDSO from it: those that
// read a clock (of a process too, which is a true call), and getcpu(2). So is
// brk(2), whose number varies from run to run. A call
// that a signal interrupts and the kernel restarts counts once more, so do not
// count an operation that gets signals.
ExactCounts SystemCallsInLog(std::string_view log);

// What the pins file keeps of an operation.
struct Pin {
  uint64_t served = 0;
  // One that is not here is one that the operation does not make.
  ExactCounts exact = {};
  // Function and its own instructions, the most first.
  std::vector<std::pair<std::string, uint64_t>> top = {};
};

// The pins file: `op/NAME COUNT` lines, for the instructions, and
// `op/NAME:CALL COUNT`, for a system call that it makes (the rows of the
// ratchet that //grows:grows_tool holds, `# shrink-only: count prefix=op/`),
// and `fn/NAME`, tab, count, tab, function lines; `#` lines are comments.
absl::StatusOr<absl::btree_map<std::string, Pin>> ParsePins(
    std::string_view text);

// The pins file as it would be right for `measured` (the operations in `order`,
// those measured), with the header comment `header`. An operation that holds
// keeps its rows of `pins`: else a change would rewrite the rows of others, and
// two changes that pass each alone would not together.
std::string RenderPins(
    std::string_view header, std::span<const std::string_view> order,
    const absl::btree_map<std::string, Pin> &pins,
    const absl::btree_map<std::string, OperationProfile> &measured);

// The file name of the pins file `path`, by which a test leaves the right one
// in its outputs.
std::string_view NameOf(std::string_view path);

// The command that copies it from `outputs`, the directory of the test's
// outputs, to `path`, and what the commit has to say.
std::string HowToCopy(std::string_view outputs, std::string_view path);

// The failures of `measured` against `pins`, one report per operation that is
// more than kInstructionPolicyPercent above or below its pin, that makes a
// system call more or less often than its pin says, or that has no pin or no
// measurement; empty when every operation holds. A report of an operation that
// moved has the functions that moved most.
std::vector<std::string> ComparePins(
    const absl::btree_map<std::string, Pin> &pins,
    const absl::btree_map<std::string, OperationProfile> &measured);

}  // namespace bedrock

#endif  // BEDROCK_TESTONLY_INSTRUCTION_PINS_H_
