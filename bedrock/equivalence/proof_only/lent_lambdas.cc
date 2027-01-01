// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Lambdas that are lent, and a function that is not, for lent_test.cc.
#include "absl/functional/function_ref.h"

namespace {
int Same(int number) { return number; }
}  // namespace

extern "C" {

int Apply(absl::FunctionRef<int(int)> function);
int PassesOn(absl::FunctionRef<int(int)> function);
int Lends(int more);
int GivesFunction();

int Apply(absl::FunctionRef<int(int)> function) { return function(1); }
int PassesOn(absl::FunctionRef<int(int)> function) { return Apply(function); }

int Lends(int more) {
  return PassesOn([&](int number) { return number + more; });
}

// It is there as long as the program.
int GivesFunction() { return PassesOn(Same); }
}
