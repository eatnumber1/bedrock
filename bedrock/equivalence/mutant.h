// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Small wrong changes of a program, which a proof has to find.
#ifndef BEDROCK_EQUIVALENCE_MUTANT_H_
#define BEDROCK_EQUIVALENCE_MUTANT_H_

#include <functional>
#include <string>
#include <vector>

#include "bedrock/equivalence/ir.h"

namespace bedrock::equivalence {

struct Mutant {
  // The block, the number of the instruction in it, and what is changed.
  std::string name;
  std::function<void(Function &)> change;
};

// One change each: another operation or comparison, a constant that is one
// more, a branch the other way around, or a store that is left out. Some may
// do the same as the function does.
std::vector<Mutant> MutantsOf(const Function &function);

// `module` without the functions that `roots` do not come to. It uses the types
// of `module`, which has to stay.
Module OnlyFor(const Module &module, std::vector<std::string> roots);

}  // namespace bedrock::equivalence

#endif  // BEDROCK_EQUIVALENCE_MUTANT_H_
