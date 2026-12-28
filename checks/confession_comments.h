// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The check of the comments that say that their code is for a case that never
// comes (docs/rules/style/reachable-cause.md).
#ifndef GROUNDRULES_CHECKS_CONFESSION_COMMENTS_H_
#define GROUNDRULES_CHECKS_CONFESSION_COMMENTS_H_

#include <string_view>
#include <vector>

#include "groundrules/refusal.h"

namespace groundrules {

// A refusal for each line of a comment of `text`, the C or C++ of the file
// `path`, that has one of the phrases, or has the start of one that goes on in
// the next line. It asks for a design in which the case is impossible, not for
// another comment. Which files to read is the project's to say: a test may
// well have the phrases.
std::vector<Refusal> ConfessionComments(std::string_view path,
                                        std::string_view text);

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_CONFESSION_COMMENTS_H_
