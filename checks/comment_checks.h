// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The checks of what a comment says and how long it is, in each language that
// comment_text.h knows. Each has a refusal for each line of `text`, the
// contents of the file `path`, that breaks its rule.
#ifndef GROUNDRULES_CHECKS_COMMENT_CHECKS_H_
#define GROUNDRULES_CHECKS_COMMENT_CHECKS_H_

#include <string_view>
#include <vector>

#include "groundrules/refusal.h"

namespace groundrules {

// No comment of more than ten lines stands directly above code. One whose lines
// are mostly citations may have twenty. A licence line does not count
// (docs/rules/style/comments-length.md).
std::vector<Refusal> LongCommentBlocks(std::string_view path,
                                       std::string_view text);

// No comment gives tests as the reason for code, and no name says that it is
// for a test.
std::vector<Refusal> NoTestOnlyComments(std::string_view path,
                                        std::string_view text);

// No comment names a step of a plan by its number
// (docs/rules/style/no-step-numbers-in-comments.md).
std::vector<Refusal> StepNumbersInComments(std::string_view path,
                                           std::string_view text);

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_COMMENT_CHECKS_H_
