// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_TOOLS_TIDY_PLUGIN_TESTONLY_PLUGIN_FINDINGS_H_
#define BEDROCK_TOOLS_TIDY_PLUGIN_TESTONLY_PLUGIN_FINDINGS_H_

#include <string>
#include <string_view>
#include <vector>

#include "absl/status/statusor.h"

namespace bedrock {

// How the plugin's `check` differs from the `// HIT` marks at the ends of the
// lines of `text`, C++ that includes `library` as a header of the system: a
// line for each finding on a line without a mark, and for each mark without
// one. None if clang-tidy finds just what is marked. An error if the text does
// not compile.
//
// The text includes `another` too, a header whose findings clang-tidy is
// configured not to report, as the lint's leaves out those of other projects.
//
// The test has the arguments --clang_tidy and --plugin.
absl::StatusOr<std::vector<std::string>> UnlikeMarks(
    std::string_view check, std::string_view library, std::string_view text,
    std::string_view another = "");

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_TIDY_PLUGIN_TESTONLY_PLUGIN_FINDINGS_H_
