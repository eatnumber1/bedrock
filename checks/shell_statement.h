// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What may stay shell where a program cannot start by itself: one statement
// (docs/rules/style/cpp-over-shell.md).
#ifndef GROUNDRULES_CHECKS_SHELL_STATEMENT_H_
#define GROUNDRULES_CHECKS_SHELL_STATEMENT_H_

#include <string_view>

namespace groundrules {

// Whether `shell` is one statement: no newline, `;`, `|`, `&` or `&&` outside
// quotes, and no backtick outside single ones. The commands of a `$( )` count.
bool IsOneShellStatement(std::string_view shell);

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_SHELL_STATEMENT_H_
