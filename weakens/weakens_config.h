// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What the weakens check (weakens.h) knows of one project: a text file of the
// project, one fact on each line. A project without one gets the defaults.
#ifndef GROUNDRULES_WEAKENS_WEAKENS_CONFIG_H_
#define GROUNDRULES_WEAKENS_WEAKENS_CONFIG_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "absl/container/flat_hash_map.h"
#include "absl/container/flat_hash_set.h"
#include "absl/status/statusor.h"
#include "absl/types/span.h"

namespace groundrules {

// How the value of a test input may change and stay free. `grows`: a
// non-negative integer that becomes a larger one. `gains`: a comma-separated
// list that keeps every element and may add some.
enum class InputDirection { kGrows, kGains };

// The test inputs, by key, that a `cmdline` attribute of a BUILD target may
// change without loosening the test. A change of any other key is a finding,
// as is any other change of the line (a word added, dropped or renamed). A
// cmdline written on one line is not read by this check: only the lines of a
// cmdline of literals joined by `+` that the text check judges are.
using InputKeys = absl::flat_hash_map<std::string, InputDirection>;

// A function that some tests assert with.
struct AssertionName {
  // The files that it is one in, a pattern as `test_paths`; they are tests.
  std::string path;
  std::string name;  // `*` in it is any text
};

// What a line of a file of expected outcomes says, and so which change of one
// lets a run do worse (weakens_expectations.h). A blank line and one that
// starts with `#` say nothing.
enum class ExpectationKind {
  // `NAME WHY`, of what may fail or does not run: an added name.
  kNames,
  // `WORDS | WHY`: other words before the ` | `.
  kRows,
  // The whole line counts, such as a pattern of what a run may show, or
  // `NAME REASON` where the test compares the reason: any other line.
  kLines,
  // A line of an expected output: any line added or gone.
  kGolden,
  // `NAME NUMBER`, a count that a run has to reach: a lower number, or none.
  kLeast,
  // `NAME NUMBER`, a cost that a run stays within: a higher number, or none.
  kMost
};

// Files of expected outcomes.
struct ExpectationFiles {
  std::string path;  // a pattern as `test_paths`
  ExpectationKind kind;
};

// A library that leaves a test program nothing to check in the builds of a
// setting (weakens_vacuous.h). Nothing checks that it does: the line says so.
struct VacuousLibrary {
  std::string label;    // as a `deps` list writes it
  std::string setting;  // a `select` key, as the file writes it
};

struct WeakensConfig {
  // The files that are tests besides those of IsTestFile (weakens.h), as path
  // patterns from the root of the repository. `*` is any text without a `/`;
  // a pattern that ends in `/` is everything below that directory.
  std::vector<std::string> test_paths = {};
  // The macros that make a test target, besides those whose name ends in
  // `_test` and those a .bzl file of the tree shows to call one.
  absl::flat_hash_set<std::string> test_macros = {};
  // The attributes, as MACRO.ATTRIBUTE, that hold a dict whose keys are tests
  // that a schedule leaves out: a name added there is a finding.
  absl::flat_hash_set<std::string> exclusions = {};
  // The attributes, as MACRO.ATTRIBUTE, whose list or dict may gain entries
  // and lose none, besides those that a macro of the tree makes tests from
  // (weakens_rosters.h).
  absl::flat_hash_set<std::string> lists = {};
  // The C++ functions that assert, besides the macros of gtest: a call in the
  // body of a function that is gone or changed is a finding.
  std::vector<AssertionName> assertions = {};
  InputKeys input_keys = {};
  // The libraries with which a test checks nothing in a build.
  std::vector<VacuousLibrary> vacuous = {};
  // The files of expected outcomes. A file is what the first that it fits says.
  std::vector<ExpectationFiles> expectations = {};
  // Whether something later compares the tests that ran before and after the
  // slice, as the history gate of dircachefs does. Then a waiver of a deleted
  // target must name its label, and one that gives a label must fit the forms
  // of weakens_waiver.h.
  bool asks_labels = false;
  // Who judges a `Weakens:` line, for the text of a refusal.
  std::string judge = "the reviewer";
};

// The lines of a config file:
//
//   # a comment
//   test | PATTERN | WHY
//   macro | NAME | WHY
//   exclusion | MACRO.ATTRIBUTE | WHY
//   list | MACRO.ATTRIBUTE | WHY
//   assertion | PATTERN | NAME | WHY
//   input | KEY | grows or gains | WHY
//   vacuous | LABEL | SETTING | WHY
//   expected | PATTERN | names, rows, lines, golden, least or most
//       | WHY (on one line)
//   labels | WHY
//   judge | WORDS

// Reads the text of a config file. An error names the line of `name` that does
// not fit, and how to mend it.
absl::StatusOr<WeakensConfig> ParseWeakensConfig(std::string_view name,
                                                 std::string_view text);

// Whether `path` fits one of the `test_paths` or `assertions` of `config`.
bool IsConfiguredTest(std::string_view path, const WeakensConfig &config);

// What the lines of the file `path` say, if it is a file of expected outcomes.
std::optional<ExpectationKind> ExpectationKindOf(std::string_view path,
                                                 const WeakensConfig &config);

// The names, `*` in them any text, of the `assertions` of `config` whose
// pattern `path` fits.
std::vector<std::string> AssertionNames(std::string_view path,
                                        const WeakensConfig &config);

// Whether `name` is one of `names` (AssertionNames).
bool IsAssertionOf(std::string_view name, absl::Span<const std::string> names);

}  // namespace groundrules

namespace dcfs {
// NOLINTNEXTLINE(google-build-using-namespace): they moved out of dcfs.
using namespace groundrules;
}  // namespace dcfs

#endif  // GROUNDRULES_WEAKENS_WEAKENS_CONFIG_H_
