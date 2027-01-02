// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Many mistakes in one build of a C++ file: each is behind a switch, and a run
// of the program turns on at most one. The switch is the number of the run,
// which Bazel gives a test that it runs several times (TEST_RUN_NUMBER). So one
// `bazel test --runs_per_test` tries them all.
//
// The mistakes are found in the text, with no compiler, so some do not compile.
// The compiler's errors say which to leave out.
#ifndef BEDROCK_TOOLS_REDUNDANT_TESTS_SWITCHED_MISTAKES_H_
#define BEDROCK_TOOLS_REDUNDANT_TESTS_SWITCHED_MISTAKES_H_

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace bedrock {

enum class MistakeKind {
  kNever,     // a condition, or an operand of ||, is false
  kAlways,    // a condition, or an operand of &&, is true
  kNegated,   // what is returned is the opposite
  kDropped,   // a statement does not run
  kOneMore,   // a number is one more
  kBoundary,  // < is <=, <= is <, > is >=, or >= is >
  kDefault,   // a function returns the default of its type
  kEmpty,     // a string literal is empty
  kOther,     // a character literal is another
  kFewer,     // a regular expression has one alternative less
  kNoFlag,    // one of the flags that `|` joins is gone
  kOnce,      // a loop stops after its first turn
  kNotFirst,  // a loop leaves out its first turn
};

struct SwitchedMistake {
  MistakeKind kind = MistakeKind::kNever;
  // The bytes of the file that it changes, and their lines, from 1.
  size_t start = 0;
  size_t end = 0;
  int first_line = 0;
  int last_line = 0;
  // kFewer and kNoFlag: the bytes that are gone.
  size_t gone_start = 0;
  size_t gone_end = 0;
  // What turns it on, from 1. The caller gives it.
  int number = 0;
};

// The mistakes that `text`, a C++ file, has a place for, in the order of their
// starts, with no number.
std::vector<SwitchedMistake> FindMistakes(std::string_view text);

// What a program may use with a mistake. One that uses more is ended as if a
// check of its own had failed.
struct PlantedLimits {
  int cpu_seconds = 0;
  // chosen: 512 MiB, as the kernel holds a few MiB for a unit test.
  static constexpr int64_t kKernelKib = 524'288;
  // By which the kernel's own memory on the machine may grow meanwhile.
  int64_t kernel_kib = kKernelKib;
};

// `text` with every one of `mistakes` in it, behind its switch. The lines keep
// their numbers.
std::string WithSwitches(std::string_view text,
                         std::span<const SwitchedMistake> mistakes,
                         const PlantedLimits &limits);

// The bytes of the statement that begins on `line` of `text`, from 1, without
// what is in a block that has statements of its own, as a lambda's body has.
std::vector<std::pair<size_t, size_t>> StatementAt(std::string_view text,
                                                   int line);

// What the mistake is, for a reader: `line 12: "a > b" is always true`.
std::string Describe(std::string_view text, const SwitchedMistake &mistake);

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_REDUNDANT_TESTS_SWITCHED_MISTAKES_H_
