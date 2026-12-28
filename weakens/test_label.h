// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// How a `Weakens:` line names a test target by its label (//PACKAGE:NAME): the
// one rule of the gate, which asks for each test that ran at BASE and not at
// TIP, and of the weakens check (weakens/weakens.h), which tells the author
// what the gate will ask.
#ifndef GROUNDRULES_WEAKENS_TEST_LABEL_H_
#define GROUNDRULES_WEAKENS_TEST_LABEL_H_

#include <string_view>

namespace groundrules {

// Whether `line` holds `label` as a word: its whole text, with no name
// character on either side, except a colon or a full stop that ends the
// sentence (`//a:u: why`). A bare target name names nothing: the tree has
// several tests of one name in different packages.
bool NamesLabel(std::string_view line, std::string_view label);

}  // namespace groundrules

namespace dcfs {
// NOLINTNEXTLINE(google-build-using-namespace): they moved out of dcfs.
using namespace groundrules;
}  // namespace dcfs

#endif  // GROUNDRULES_WEAKENS_TEST_LABEL_H_
