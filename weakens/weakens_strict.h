// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Whether a changed assertion checks as much as the one it replaces: it wants
// another exact value, or what it wants implies what was wanted before. The
// weakens check (weakens/weakens.h) asks no reason for such a change.
#ifndef GROUNDRULES_WEAKENS_WEAKENS_STRICT_H_
#define GROUNDRULES_WEAKENS_WEAKENS_STRICT_H_

#include <string>
#include <vector>

namespace groundrules {

// An assertion call: the name of its macro or method, and its arguments with
// their layout gone.
struct AssertionCall {
  std::string name;
  std::vector<std::string> args;
};

// Whether the assertion `to` is about the same subject as `from` and at least
// as strict. Where the text does not show it, it is not.
bool IsAsStrict(const AssertionCall &from, const AssertionCall &to);

}  // namespace groundrules

#endif  // GROUNDRULES_WEAKENS_WEAKENS_STRICT_H_
