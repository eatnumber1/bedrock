// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What the BUILD file tells a test: `args = ["--table=$(rootpath :table)"]` of
// the target, read with TestArgument("table"). gtest's main leaves arguments
// that it does not know alone.
#ifndef BEDROCK_TESTONLY_TEST_ARGUMENT_H_
#define BEDROCK_TESTONLY_TEST_ARGUMENT_H_

#include <optional>
#include <string>
#include <string_view>

namespace bedrock {

// The value of the argument `--NAME=VALUE` of this process, if it has one.
std::optional<std::string> FindTestArgument(std::string_view name);

// The same, but a test failure if it has none, and then empty: a check that
// reads its input from it cannot pass without it.
std::string TestArgument(std::string_view name);

// The same of a path that is relative to the directory in which the test
// starts, such as a $(rootpath), made absolute.
std::string TestArgumentPath(std::string_view name);

}  // namespace bedrock

// Code in namespace dcfs writes these names unqualified.
namespace dcfs {
// NOLINTNEXTLINE(google-build-using-namespace): they moved out of dcfs.
using namespace bedrock;
}  // namespace dcfs

#endif  // BEDROCK_TESTONLY_TEST_ARGUMENT_H_
