// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Which virtual functions a call may run.
//
// An object of C++ has the address of a table with its virtual functions, and a
// call takes the one that it wants from there, by its number. Which table an
// object has is not followed, so a call may run what any table of the program
// has at that number.
#ifndef BEDROCK_EQUIVALENCE_VIRTUAL_FUNCTIONS_H_
#define BEDROCK_EQUIVALENCE_VIRTUAL_FUNCTIONS_H_

#include <string_view>

#include "absl/base/nullability.h"
#include "absl/container/btree_set.h"
#include "absl/container/flat_hash_map.h"
#include "bedrock/equivalence/ir.h"

namespace bedrock {

// Whether it is the name of such a table, or of one that an object has while it
// is made.
bool IsVirtualTable(std::string_view name);

struct VirtualFunctions {
  absl::btree_set<std::string_view> functions = {};
  // Whether it may be any other, too: that of a table that the program only
  // declares, or that can change.
  bool is_any = false;
};

// Whether the program names a table that it does not define or that can change,
// so that someone else says what is in it.
bool HasTableOfOthers(const Module &module);

// For each load that gives the address of a virtual function, by what clang
// says of the types of loads, those that it may give. The program has to be
// whole. That an object has the address of a table as the program writes it,
// and not a computed one, that of a library, or one of no known length, is left
// to prove. What it gives points into `module`.
absl::flat_hash_map<const Instruction *absl_nonnull, VirtualFunctions>
VirtualFunctionsIn(const Module &module);

}  // namespace bedrock

#endif  // BEDROCK_EQUIVALENCE_VIRTUAL_FUNCTIONS_H_
