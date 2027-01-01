// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What each call through a pointer may run.
//
// The addresses of functions are followed through registers, the cells of
// places.h, and calls by name. A cell is known if its own address is used only
// to load and to store, and a parameter if its function is called by name only.
// What is loaded from another place, or from one that nothing names, may
// be each function that has its address taken anywhere. So may what a call
// through a pointer gives back.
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
  // Whether it may be a function that is not in the program.
  bool is_outside = false;
};

struct ProgramTargets {
  // For each call through a pointer.
  absl::flat_hash_map<const Instruction *absl_nonnull, CallTargets> calls = {};
  // What `calls` takes for granted: what rests on it has these left to prove.
  // - "address F", "copy F": where F stores what may be the address of a
  //   function, or copies to, nothing names a member or a variable, and it is
  //   none.
  // - "outside F", "assembly F", "pointer F": F itself, which is not in the
  //   program, assembly in F, or what F calls through a pointer, stores none in
  //   memory that it is given, but where the call names that.
  // - "arguments F": F calls through a pointer only what takes such arguments.
  // - "callers F", "variable V": nobody outside of the program calls F by its
  //   name, and nobody there stores the address of a function in V by its name.
  absl::btree_set<std::string> assumed = {};
};

// The program `is_whole` if nobody else has code for it, as a kernel has for a
// module. All of the text has to be read, as one function that is not may store
// anything. That a call runs the function that its address was computed from is
// taken for granted, too.
ProgramTargets TargetsIn(const Module &module, bool is_whole);

}  // namespace bedrock

#endif  // BEDROCK_EQUIVALENCE_TARGETS_H_
