// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Globs with `*` for any run of characters and `?` for one, such as gtest's
// --gtest_filter has.
#ifndef BEDROCK_TESTONLY_GLOB_MATCH_H_
#define BEDROCK_TESTONLY_GLOB_MATCH_H_

#include <string_view>

namespace bedrock {

// Whether `name` matches `pattern`, all of it.
bool GlobMatches(std::string_view pattern, std::string_view name);

}  // namespace bedrock

#endif  // BEDROCK_TESTONLY_GLOB_MATCH_H_
