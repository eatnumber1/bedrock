// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_TESTONLY_OWN_FILTER_H_
#define BEDROCK_TESTONLY_OWN_FILTER_H_

#include <optional>
#include <string>
#include <string_view>

namespace bedrock {

// Whether `name` (`suite.case`, with `/` in a parameterized or typed name)
// matches gtest's `--gtest_filter` `filter`:
// `positive:positive-negative:negative`, an empty positive side before `-`
// meaning `*`, `*` and `?` as gtest has them.
bool GtestFilterMatches(std::string_view filter, std::string_view name);

// The last `--gtest_filter=` of `cmdline` (/proc/self/cmdline's NUL-separated
// arguments), or nullopt when the target gave none.
std::optional<std::string> TargetGtestFilter(std::string_view cmdline);

// After InitGoogleMock: if GTEST_FILTER and the target's --gtest_filter are
// both there, sets gtest's filter to the cases that match both. 0, or 1
// after printing that no case matches both. own_filter_main calls this.
// A binary with a main of its own does not: its Environment then fails
// the run when both filters are there, as the old refusal did.
int ApplyBothFilters();

}  // namespace bedrock

// Code in namespace dcfs writes these names unqualified.
namespace dcfs {
// NOLINTNEXTLINE(google-build-using-namespace): they moved out of dcfs.
using namespace bedrock;
}  // namespace dcfs

#endif  // BEDROCK_TESTONLY_OWN_FILTER_H_
