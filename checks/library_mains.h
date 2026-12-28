// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The check of the libraries that become a program's main file
// (docs/rules/style/flags-in-main-only.md).
#ifndef GROUNDRULES_CHECKS_LIBRARY_MAINS_H_
#define GROUNDRULES_CHECKS_LIBRARY_MAINS_H_

#include <string_view>
#include <vector>

#include "groundrules/refusal.h"

namespace groundrules {

// A refusal if `text`, the C++ source `path` of the cc_library `label`, defines
// main and names a flag. A library with a main and no flag, as gtest_main, is
// taken, and so is a header.
std::vector<Refusal> LibraryDefinesMain(std::string_view path,
                                        std::string_view text,
                                        std::string_view label);

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_LIBRARY_MAINS_H_
