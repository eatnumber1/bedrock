// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The verdict of the style checks over what the style lint's actions wrote.
#ifndef DCFS_TOOLS_STYLE_VERDICT_H_
#define DCFS_TOOLS_STYLE_VERDICT_H_

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/container/flat_hash_set.h"
#include "absl/status/statusor.h"
#include "tools/style/function_listing.h"
#include "tools/style/tidy_output.h"

namespace dcfs {

// The files that the verdict reads the findings against.
struct StyleLists {
  std::string allowlist;  // tools/style_checks_allow.txt
  // tools/thin_syscall_twin_sites.txt. None: the project has no Backing* layer,
  // and no call of a thin function is a finding.
  std::optional<std::string> thin_allowlist = "";
  // tools/unordered_walk_sites.txt, where the comment above each line says
  // why the order of the walk cannot escape.
  std::string walk_allowlist;
  // Where bedrock-unstable-element leaves all code out, each directory with the
  // reason above it (excepted_directories.h).
  std::string excepted_directories;
  std::string tidy_config;  // .clang-tidy
  std::string macros;       // tools/approved_macros.txt
};

// Our C++ sources, text by path below the workspace.
using Sources = absl::btree_map<std::string, std::string>;

struct LintFindings {
  std::vector<StyleFinding> findings;
  FunctionListing functions;
  std::vector<std::string> failures;
  // The macros that cppcoreguidelines-macro-usage reports, allowed ones too.
  absl::flat_hash_set<std::string> macros;
  // The macros that some file of ours defines, approved ones too.
  absl::flat_hash_set<std::string> defined;
};

// The findings in the files `outputs` (`*.tidy.txt` and `*.parse.txt`), each
// once however many files include its header, less what `macros`
// (tools/approved_macros.txt) allows: the definitions of its macros, and the
// use of those that have an allowance. The calls of
// `assert` in `sources` are findings too: clang-tidy skips what a macro of a
// system header expands to.
absl::StatusOr<LintFindings> ReadLintFindings(
    std::span<const std::string> outputs, std::string_view macros,
    const Sources &sources);

// Every C++ target has its files analysed: `expected` has a line
// `//pkg:target path` for each (`*` for a target with a generated source: any
// output of it).
std::vector<std::string> UnanalysedProblems(
    std::string_view expected, std::span<const std::string> outputs);

struct StyleVerdict {
  std::vector<std::string> problems;
  std::vector<std::string> report;  // how many findings each rule has
};

// The verdict over the whole repository.
absl::StatusOr<StyleVerdict> JudgeTree(const LintFindings &found,
                                       const StyleLists &lists,
                                       const Sources &sources);

// The problems of the files `scope` alone, when `found` is of some
// translation units: what JudgeTree says of those files, less what a part of
// the outputs cannot answer. That is a stale line or allowance of a macro, and
// a stale line of a header, whose findings come from every translation unit
// that includes it.
absl::StatusOr<std::vector<std::string>> JudgeFiles(
    const LintFindings &found, const StyleLists &lists, const Sources &sources,
    const absl::btree_set<std::string> &scope);

}  // namespace dcfs

#endif  // DCFS_TOOLS_STYLE_VERDICT_H_
