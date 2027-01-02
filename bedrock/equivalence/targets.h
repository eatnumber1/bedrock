// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What each call through a pointer may run.
//
// The addresses of functions are followed through registers, the cells of
// places.h, and calls by name. A cell is known if its own address is used only
// to load and to store, and a parameter if its function is called by name only.
// What is loaded from another place, or from one that nothing names, may
// be each function that has its address taken anywhere. So may what a call
// through a pointer gives back. Virtual functions are in virtual_functions.h.
#ifndef BEDROCK_EQUIVALENCE_TARGETS_H_
#define BEDROCK_EQUIVALENCE_TARGETS_H_

#include <string>

#include "absl/base/nullability.h"
#include "absl/container/btree_set.h"
#include "absl/container/flat_hash_map.h"
#include "bedrock/equivalence/ir.h"

namespace bedrock {

struct CallTargets {
  // Every function of the program that it may run.
  absl::btree_set<std::string> functions = {};
  // Their addresses come there too, but they take other arguments.
  absl::btree_set<std::string> unlike = {};
  // Whether the address is from a place that is not known. Then `functions` has
  // all that take such arguments.
  bool is_by_signature = false;
  // Whether it may be a function that is not in the program, or one of it whose
  // address only someone outside of it has.
  bool is_outside = false;
};

struct ProgramTargets {
  // For each call through a pointer.
  absl::flat_hash_map<const Instruction *absl_nonnull, CallTargets> calls = {};
  // What `calls` takes for granted, such as "address F", "types" or
  // "callers F": what rests on it has these left to prove. README.md says what
  // each means.
  absl::btree_set<std::string> assumed = {};
};

// The program `is_whole` if nobody else has code for it, as a kernel has for a
// module. All of the text has to be read, as one function that is not may store
// anything. That a call runs the function that its address was computed from is
// taken for granted, too.
ProgramTargets TargetsIn(const Module &module, bool is_whole);

}  // namespace bedrock

#endif  // BEDROCK_EQUIVALENCE_TARGETS_H_
