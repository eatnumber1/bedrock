// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The main of a shared_state_test (shared_state.bzl): fails unless what the
// requests of the program share and nothing guards is what LIST has.
//
//   shared_state_test_main LIST SERVING ROOT... -- FACTS...
//
// SERVING is the function that serves, and each ROOT a type whose object the
// requests share. Each FACTS has those of one source.
#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <span>
#include <string>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_join.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/whole_file.h"
#include "tools/shared_state/facts.h"
#include "tools/shared_state/judge.h"
#include "tools/shared_state/unguarded_list.h"

namespace {

// The list and the function, before the roots.
constexpr size_t kBeforeRoots = 2;

// What is wrong.
absl::StatusOr<std::vector<std::string>> Run(
    std::span<const std::string> args) {
  auto dashes = std::ranges::find(args, "--");
  auto before = static_cast<size_t>(dashes - args.begin());
  if (before <= kBeforeRoots || before == args.size()) {
    return bedrock::InvalidArgumentErrorBuilder()
           << "usage: shared_state_test_main LIST SERVING ROOT... -- FACTS...";
  }
  std::span<const std::string> roots =
      args.subspan(kBeforeRoots, before - kBeforeRoots);
  bedrock::FactLines facts;
  for (const std::string &path : args.subspan(before + 1)) {
    ASSIGN_OR_RETURN(std::string text, bedrock::ReadFileToString(path));
    RETURN_IF_ERROR(bedrock::AddFacts(path, text, facts));
  }
  ASSIGN_OR_RETURN(
      std::vector<bedrock::SharedFinding> findings,
      bedrock::Judge(
          facts, {.serving = args[1], .roots = {roots.begin(), roots.end()}}));
  ASSIGN_OR_RETURN(std::string list, bedrock::ReadFileToString(args.front()));
  return bedrock::CompareWithList(findings, list);
}

}  // namespace

// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc can escape.
int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> args =
      bedrock::SpanOf(argv, static_cast<size_t>(argc)).subspan(1);
  absl::StatusOr<std::vector<std::string>> wrong =
      Run(std::vector<std::string>(args.begin(), args.end()));
  if (wrong.ok() && wrong->empty()) return 0;
  std::string text =
      wrong.ok() ? absl::StrJoin(*wrong, "\n") : wrong.status().ToString();
  absl::FPrintF(stderr, "%s", absl::StrCat(text, "\n"));
  return 1;
}
