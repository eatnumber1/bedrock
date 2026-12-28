// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The statements of C and C++ source that is read without a compiler. The
// `code` of each function is what CodeText of tools/style/cxx_text.h makes.
#ifndef GROUNDRULES_CHECKS_CODE_STATEMENTS_H_
#define GROUNDRULES_CHECKS_CODE_STATEMENTS_H_

#include <cstddef>
#include <string_view>
#include <vector>

#include "absl/functional/function_ref.h"
#include "checks/comment_text.h"

namespace groundrules {

// The arguments that `list`, the inside of a call's parentheses, holds.
std::vector<std::string_view> CodeArguments(std::string_view list);

// The line of `at`, from 1.
int LineOfOffset(std::string_view code, size_t at);

// Whether `accepts` one of the comments on the lines of the statement around
// `begin`, up to `end`, or on the lines of comment directly above it. Each line
// of a comment is given to `accepts` by itself.
bool StatementHasComment(const CommentLines &comments, std::string_view code,
                         size_t begin, size_t end,
                         absl::FunctionRef<bool(std::string_view)> accepts);

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_CODE_STATEMENTS_H_
