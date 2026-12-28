// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Many mistakes in one build of a C++ file: each is behind a switch, and a run
// of the program turns on at most one. The switch is the number of the run,
// which Bazel gives a test that it runs several times (TEST_RUN_NUMBER). So one
// `bazel test --runs_per_test` tries them all.
//
// The mistakes are found in the text, with no compiler, so some do not compile.
// The compiler's errors say which to leave out.
#ifndef BEDROCK_TOOLS_OWN_MISTAKES_SWITCHED_MISTAKES_H_
#define BEDROCK_TOOLS_OWN_MISTAKES_SWITCHED_MISTAKES_H_

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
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
  // kFewer: the bytes that are gone.
  size_t gone_start = 0;
  size_t gone_end = 0;
  // What turns it on, from 1. The caller gives it.
  int number = 0;
};

// The mistakes that `text`, a C++ file, has a place for, in the order of their
// starts, with no number.
std::vector<SwitchedMistake> FindMistakes(std::string_view text);

// `text` with every one of `mistakes` in it, behind its switch. The lines keep
// their numbers. A program that works for more than `cpu_seconds` with a
// mistake is taken for one that never ends.
std::string WithSwitches(std::string_view text,
                         std::span<const SwitchedMistake> mistakes,
                         int cpu_seconds);

// What the mistake is, for a reader: `line 12: "a > b" is always true`.
std::string Describe(std::string_view text, const SwitchedMistake &mistake);

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_OWN_MISTAKES_SWITCHED_MISTAKES_H_
