// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The checks of the language that a file is in: what is new is C++.
#ifndef GROUNDRULES_CHECKS_LANGUAGE_CHECKS_H_
#define GROUNDRULES_CHECKS_LANGUAGE_CHECKS_H_

#include <string_view>
#include <vector>

#include "groundrules/refusal.h"

namespace groundrules {

// No file is a shell script, by its name or its shebang, and none holds the
// shebang of a shell, as the text of a script that it writes. Shell that has no
// shebang (`sh -c`) is not seen, nor is a shebang put together from pieces.
std::vector<Refusal> ShellInTheTree(std::string_view path,
                                    std::string_view text);

// No shell script waits by `sleep`: it waits for the event
// (docs/rules/style/no-timers.md).
std::vector<Refusal> ShellSleeps(std::string_view path, std::string_view text);

// Whether PythonFrozen knows what `path` is: Python or a file of Bazel.
bool MayAddPython(std::string_view path);

// No file is Python, and no BUILD or .bzl file has a py_binary or a py_library.
std::vector<Refusal> PythonFrozen(std::string_view path, std::string_view text);

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_LANGUAGE_CHECKS_H_
