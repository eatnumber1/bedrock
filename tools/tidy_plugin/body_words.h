// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// A hash of what a function says, to know it again under another name.
#ifndef BEDROCK_TOOLS_TIDY_PLUGIN_BODY_WORDS_H_
#define BEDROCK_TOOLS_TIDY_PLUGIN_BODY_WORDS_H_

#include <string>

#include "clang/AST/Decl.h"

namespace bedrock {

// Of the words of `definition`, as the source has them, before any macro: all
// behind its name, and for a function the parameters of its template and the
// type of its result. A use of itself counts as that. It may be a variable, for
// the lambdas that it begins with. Empty if the words are in two files.
std::string HashOfWords(const clang::ValueDecl &definition);

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_TIDY_PLUGIN_BODY_WORDS_H_
