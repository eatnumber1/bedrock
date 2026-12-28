// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The checks of the test cases of one file that are alike
// (docs/rules/style/test-each-behaviour-one-way.md, and of the last one
// docs/rules/style/share-expensive-setup.md). Each has a refusal for
// each case of `text`, the contents of the file `path`, that is like an earlier
// one. Cases of two files are not compared.
#ifndef GROUNDRULES_CHECKS_TEST_CASE_CHECKS_H_
#define GROUNDRULES_CHECKS_TEST_CASE_CHECKS_H_

#include <string_view>
#include <vector>

#include "groundrules/refusal.h"

namespace groundrules {

// No case has the body of another.
std::vector<Refusal> DuplicateTests(std::string_view path,
                                    std::string_view text);

// Cases that differ in their values alone are one TEST_P.
std::vector<Refusal> VariantTests(std::string_view path, std::string_view text);

// Cases that do the same and then expect other things of it are one case. What
// the setup costs is not seen: where it is cheap and two names read better, say
// so in the list of exceptions.
std::vector<Refusal> NeighbourTests(std::string_view path,
                                    std::string_view text);

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_TEST_CASE_CHECKS_H_
