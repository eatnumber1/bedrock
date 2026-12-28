// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The check that no two targets run the same test
// (docs/rules/style/test-each-behaviour-one-way.md).
#ifndef GROUNDRULES_CHECKS_TWIN_TESTS_H_
#define GROUNDRULES_CHECKS_TWIN_TESTS_H_

#include <vector>

#include "checks/source_tree.h"
#include "checks/tree_refusal.h"

namespace groundrules {

// Each test of a build file that differs from one above it only in what does
// not change what runs: its name, its size and timeout, its shards, its tags,
// its visibility and whether it may be tried again. An argument that is not
// known here makes two tests different. So does the tag `manual`, for a test
// that only a person runs.
std::vector<TreeRefusal> TwinTests(const SourceTree &tree);

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_TWIN_TESTS_H_
