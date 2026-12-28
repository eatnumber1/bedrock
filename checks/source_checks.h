// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Every check of this directory that reads one file, as one function, so that a
// project has a new check as soon as it moves its pin of bedrock.
#ifndef GROUNDRULES_CHECKS_SOURCE_CHECKS_H_
#define GROUNDRULES_CHECKS_SOURCE_CHECKS_H_

#include <string_view>
#include <vector>

#include "checks/exceptions.h"
#include "groundrules/refusal.h"

namespace groundrules {

// Whether `path` is C or C++, which the aspect gives the checks to read. Those
// of another language have only tree_checks.h.
bool IsReadByChecks(std::string_view path);

// What the checks refuse of `text`, the contents of the file `path` of any
// language, after `exceptions`. Each check says for itself which files it
// reads, and none reads what is below a testdata/.
std::vector<Refusal> SourceChecks(
    std::string_view path, std::string_view text,
    const std::vector<Exception> &exceptions = {});

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_SOURCE_CHECKS_H_
