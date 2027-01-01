// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Which functions run only while another one does that lends them a variable.
//
// absl::FunctionRef has the address of a lambda, and that of a function that
// calls a lambda of this type. Whoever calls a FunctionRef may run each such
// function of the program, by its type. But the lambda is a variable, and is
// gone when the function returns that has it. So until then, and no longer, the
// lambda may run: what it does is done by who lends it.
//
// The same is so of each struct that is given both addresses in one function.
#ifndef BEDROCK_EQUIVALENCE_LENT_H_
#define BEDROCK_EQUIVALENCE_LENT_H_

#include <string>

#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "bedrock/equivalence/ir.h"

namespace bedrock {

struct Loans {
  // By the function that is lent, those that have the variables. It runs only
  // while one of them does, and there any call may run it, also in another
  // thread. A coroutine lends none: it may wait while its variables are there.
  absl::btree_map<std::string, absl::btree_set<std::string>> lenders = {};
  // What is taken for granted of these: "lent STRUCT" and "callers F", as
  // README.md has them.
  absl::btree_set<std::string> assumed = {};
};

// Of a program that `is_whole`, as TargetsIn() has it. Of another none is
// known.
Loans LoansIn(const Module &module, bool is_whole);

}  // namespace bedrock

#endif  // BEDROCK_EQUIVALENCE_LENT_H_
