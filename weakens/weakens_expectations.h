// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The files of expected outcomes that a project names in its config file
// (weakens_config.h): lists of the tests that may fail or do not run, and the
// numbers that a test holds a run to. A change that lets a run do worse than
// before is a finding of the weakens check (weakens.h). A tightening, another
// order and a comment are none.
#ifndef GROUNDRULES_WEAKENS_WEAKENS_EXPECTATIONS_H_
#define GROUNDRULES_WEAKENS_WEAKENS_EXPECTATIONS_H_

#include <vector>

#include "weakens/weakens.h"
#include "weakens/weakens_config.h"

namespace groundrules {

// The loosenings (kLoosened findings) that a change makes to `file`, a file of
// `kind`, from its `old_contents` and `new_contents`. A finding names the
// entry.
std::vector<WeakensFinding> ExpectationFindings(ExpectationKind kind,
                                                const FileDiff &file);

}  // namespace groundrules

#endif  // GROUNDRULES_WEAKENS_WEAKENS_EXPECTATIONS_H_
