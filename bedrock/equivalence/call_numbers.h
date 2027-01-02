// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What one call of a function calculates, if nothing is known of the memory.
//
// machine.h follows each path of a program to prove something of it. This says
// at once, for a whole program, what a helper such as set_bit makes of the
// constants that a caller gives it: a number is a constant, or is made of what
// is not known, which has a name. It proves nothing and refuses nothing.
#ifndef BEDROCK_EQUIVALENCE_CALL_NUMBERS_H_
#define BEDROCK_EQUIVALENCE_CALL_NUMBERS_H_

#include <string_view>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/container/flat_hash_map.h"
#include "absl/container/flat_hash_set.h"
#include "bedrock/equivalence/ir.h"
#include "bedrock/equivalence/term.h"

namespace bedrock {

class CallNumbers {
 public:
  // `arguments` are those of the call, one for each parameter. Both others have
  // to stay while this is used.
  CallNumbers(const Function &function, const std::vector<TermRef> &arguments,
              Terms &terms);

  // A number of the function. Two that are one term are equal where both are
  // known, also if a loop has made them more than once.
  TermRef Of(const Value &value);
  // The address that a getelementptr gives, also one that the function does not
  // have, of its registers.
  TermRef OfStep(const Instruction &step);
  // Whether `address` is that of a variable on the stack that is only loaded
  // and stored, so that no other address is of it.
  bool IsOfAVariable(const Value &address) const {
    return address.kind == Value::Kind::kRegister &&
           own_.contains(address.name);
  }

 private:
  // A variable of `own_` that is stored no more than once.
  struct Variable {
    const Instruction *absl_nullable store = nullptr;  // the one that there is
    bool is_first = false;  // it is before all that is done twice
  };

  void AddVariables();
  // The variable whose address `address` is, if it is one of `variables_`. A
  // variable of the program may have the same name.
  absl::flat_hash_map<std::string_view, Variable>::iterator FindVariable(
      const Value &address);
  // `value` is used, and not as the address of a load or a store.
  void Lose(const Value &value);
  // These give `unknown` for what they do not know.
  TermRef OfInstruction(const Instruction &instruction, TermRef unknown);
  TermRef OfLoad(const Instruction &load, TermRef unknown);
  TermRef OfCast(const Instruction &cast, TermRef unknown);
  TermRef OfBinary(const Instruction &binary);

  const Function &function_;
  Terms &terms_;
  absl::flat_hash_map<std::string_view, TermRef> registers_;
  absl::flat_hash_map<std::string_view, const Instruction *absl_nonnull> made_;
  absl::flat_hash_map<std::string_view, Variable> variables_;
  absl::flat_hash_set<std::string_view> own_;  // those of IsOfAVariable
};

}  // namespace bedrock

#endif  // BEDROCK_EQUIVALENCE_CALL_NUMBERS_H_
