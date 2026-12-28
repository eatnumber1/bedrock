// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The check of docs/rules/style/proofs-instead-of-tests.md: a C++ test case
// that a range of commits adds has a comment that says why it is no proof and
// what was tried. Whether the reason is true is the reviewer's to judge.
//
// A case that the range renames, moves to another file or changes is not new.
// Only cases of googletest are seen, and not those that a macro of a project
// makes.
#ifndef GROUNDRULES_WEAKENS_NEW_TESTS_H_
#define GROUNDRULES_WEAKENS_NEW_TESTS_H_

#include <string>
#include <string_view>
#include <vector>

#include "absl/status/statusor.h"
#include "groundrules/refusal.h"
#include "weakens/command_runner.h"

namespace groundrules {

// A file that a range changes, before and after it. One that is not there is
// empty.
struct ChangedFile {
  std::string path;
  std::string before = {};
  std::string after = {};
};

// Whether a comment says why there is no proof: it has the words `no proof`,
// and `tried` for what was tried, or that nothing was.
bool SaysWhyNoProof(std::string_view comment);

// A refusal for each case that `files` add without such a comment, which is
// right above the case, or above the first `#include` for the whole file.
std::vector<Refusal> NewTestsWithoutReason(
    const std::vector<ChangedFile> &files);

// The same for what `last` has and `base` has not, or for the commits from
// `first` to `last` if `base` is empty. An error means no verdict.
absl::StatusOr<std::vector<Refusal>> CheckNewTests(CommandRunner &runner,
                                                   std::string_view first,
                                                   std::string_view base,
                                                   std::string_view last);

}  // namespace groundrules

#endif  // GROUNDRULES_WEAKENS_NEW_TESTS_H_
