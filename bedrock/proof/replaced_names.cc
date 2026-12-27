// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/proof/replaced_names.h"

#include <stdlib.h>  // NOLINT(modernize-deprecated-headers): include-cleaner finds WIFEXITED here

#include <string>
#include <string_view>
#include <vector>

#include "absl/container/btree_set.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "bedrock/status.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/process.h"

namespace bedrock {
namespace {

absl::StatusOr<absl::btree_set<std::string>> List(
    const std::vector<std::string> &argv) {
  ASSIGN_OR_RETURN(ProgramRun run,
                   RunProgram(argv.front(), argv, Capture::kStdout));
  if (!WIFEXITED(run.wait_status) || WEXITSTATUS(run.wait_status) != 0) {
    return InternalErrorBuilder()
           << argv.front() << " " << DescribeWaitStatus(run.wait_status);
  }
  absl::btree_set<std::string> names =
      absl::StrSplit(run.output, '\n', absl::SkipEmpty());
  return names;
}

}  // namespace

absl::StatusOr<DefinedNames> NamesDefinedIn(std::string_view nm,
                                            std::string_view module) {
  std::vector<std::string> argv = {std::string(nm), "--defined-only",
                                   "--extern-only", "--format=just-symbols",
                                   std::string(module)};
  DefinedNames names;
  ASSIGN_OR_RETURN(names.all, List(argv));
  argv.emplace_back("--no-weak");
  ASSIGN_OR_RETURN(names.strong, List(argv));
  return names;
}

std::string ReplacedNames(const DefinedNames &roots, const DefinedNames &rest) {
  std::string replaced;
  for (const std::string &name : roots.all) {
    bool strong = roots.strong.contains(name) || rest.strong.contains(name);
    if (strong && rest.all.contains(name)) {
      absl::StrAppend(&replaced, name, "\n");
    }
  }
  return replaced;
}

}  // namespace bedrock
