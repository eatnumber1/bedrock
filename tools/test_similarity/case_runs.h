// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What each case of one googletest program runs, for a target whose cases are
// to be compared: Bazel's coverage has one file for the whole target. Each case
// runs in a process of its own, so that nothing of another case is in it.
#ifndef BEDROCK_TOOLS_TEST_SIMILARITY_CASE_RUNS_H_
#define BEDROCK_TOOLS_TEST_SIMILARITY_CASE_RUNS_H_

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/statusor.h"
#include "tools/test_similarity/reached_code.h"

namespace bedrock {

struct CaseSetting {
  // A test program that Bazel built with coverage.
  std::string program = {};
  // LLVM's programs, of the release that compiled `program`.
  std::string llvm_profdata = {};
  std::string llvm_cov = {};
  // A directory that exists. Each case has a new one in it as its TEST_TMPDIR,
  // which stays.
  std::string scratch = {};
  // How many cases run at once.
  int jobs = 1;
};

struct CaseRuns {
  // The lines that each case ran and how often (Points::kTimes), by the name
  // of the case, SUITE.CASE.
  ReachedByTest reached = {};
  // The cases that did not pass here. How far they came says nothing.
  std::vector<std::string> failed = {};
};

// The names in what a googletest program prints for --gtest_list_tests, but
// for the disabled ones.
std::vector<std::string> ParseCaseList(std::string_view list);

// Runs each case, and leaves out those that ran fewer lines of the files under
// `prefixes` than `least`. They run on this machine as the caller, with no
// sandbox: a case that mounts or kills does so here.
absl::StatusOr<CaseRuns> RunCases(const CaseSetting &setting,
                                  std::span<const std::string> prefixes,
                                  size_t least);

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_TEST_SIMILARITY_CASE_RUNS_H_
