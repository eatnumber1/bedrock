// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/source_checks.h"

#include <iterator>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/no_destructor.h"
#include "absl/functional/function_ref.h"
#include "absl/strings/match.h"
#include "absl/strings/strip.h"
#include "checks/check_names.h"
#include "checks/code_checks.h"
#include "checks/comment_checks.h"
#include "checks/comment_text.h"
#include "checks/confession_comments.h"
#include "checks/exceptions.h"
#include "checks/guarantee_checks.h"
#include "checks/language_checks.h"
#include "checks/list_checks.h"
#include "checks/repository_rule_checks.h"
#include "checks/source_tree.h"
#include "checks/test_case_checks.h"
#include "checks/text_checks.h"
#include "checks/time_verdict_checks.h"
#include "checks/wait_timeout_checks.h"
#include "checks/waiting_loop_checks.h"
#include "groundrules/refusal.h"
#include "re2/re2.h"

namespace groundrules {
namespace {

bool IsTest(std::string_view path) {
  return path.ends_with("_test.cc") || path.ends_with("_test.c");
}

// A file that a test reads, not code of the project.
bool IsTestData(std::string_view path) {
  return path.starts_with("testdata/") || absl::StrContains(path, "/testdata/");
}

// What only a test links or runs.
bool IsOfTests(std::string_view path) {
  return IsTest(path) || path.starts_with("test/") ||
         absl::StrContains(path, "/testonly/") ||
         absl::StrContains(BaseName(path), "_testonly.");
}

bool IsAny(std::string_view) { return true; }

bool IsCode(std::string_view path) {
  return IsReadByChecks(path) && !IsTest(path);
}

bool IsProductCode(std::string_view path) {
  return IsReadByChecks(path) && !IsOfTests(path);
}

// A tool may be about tests.
bool IsProductCodeButTools(std::string_view path) {
  return IsProductCode(path) && !path.starts_with("tools/");
}

bool IsMarkdown(std::string_view path) { return path.ends_with(".md"); }

// A page of the reference: one directly in docs/.
bool IsReferencePage(std::string_view path) {
  return absl::ConsumePrefix(&path, "docs/") && IsMarkdown(path) &&
         !absl::StrContains(path, '/');
}

bool IsPython(std::string_view path) { return path.ends_with(".py"); }

bool IsOurs(std::string_view path) { return !path.starts_with("third_party/"); }

bool IsOurCompiledCode(std::string_view path) {
  return IsOurs(path) && (IsCxxFile(path) || path.ends_with(".c"));
}

// C has no status to return.
bool IsOurCxx(std::string_view path) { return IsOurs(path) && IsCxxFile(path); }

// What a test runs to its verdict. The harness around it, in test/ too, ends a
// hang by the clock.
bool IsOurVerdictCode(std::string_view path) {
  return IsOurCompiledCode(path) &&
         (IsTest(path) || absl::StrContains(path, "/testonly/") ||
          path.starts_with("test/qemu/guest/"));
}

// A page of docs/ is no list that a check reads.
bool MayBeList(std::string_view path) {
  return path.ends_with(".txt") && !path.starts_with("docs/");
}

bool IsBzl(std::string_view path) { return path.ends_with(".bzl"); }

bool IsBuildOrBzl(std::string_view path) {
  return IsBzl(path) || BaseName(path) == "BUILD.bazel";
}

// The first process of a guest is a script with no suffix.
bool IsOurScript(std::string_view path) {
  return IsOurs(path) && (path.ends_with(".sh") || BaseName(path) == "init");
}

// A script, or code that is compiled, but for what is not ours.
bool IsOurProgram(std::string_view path) {
  return IsOurs(path) && (IsReadByChecks(path) || IsPython(path) ||
                          path.ends_with(".awk") || IsOurScript(path));
}

// Code in any language but shell, whose every variable looks the same. That in
// third_party/ is ours where it is not in testdata/.
bool IsAnyProgram(std::string_view path) {
  return IsReadByChecks(path) || IsPython(path) || IsBuildOrBzl(path);
}

// Whether the long lines and the split spans of `path` are ours to mend. A rule
// file is read in the page that is made from it.
bool IsRead(std::string_view path) {
  static const absl::NoDestructor<RE2> kRuleFile("^docs/rules/[^/]+/");
  return IsOurs(path) && !RE2::PartialMatch(path, *kRuleFile);
}

bool IsOurMarkdown(std::string_view path) {
  return IsMarkdown(path) && IsRead(path);
}

// What no formatter wraps.
bool IsWrappedByHand(std::string_view path) {
  return IsRead(path) &&
         (IsMarkdown(path) || IsPython(path) || path.ends_with(".sh") ||
          path.ends_with(".bzl") || BaseName(path) == "BUILD.bazel" ||
          BaseName(path) == ".bazelrc");
}

struct SourceCheck {
  std::string_view name;
  absl::FunctionRef<std::vector<Refusal>(std::string_view path,
                                         std::string_view text)>
      run;
  // Whether it reads the file. A test of a check may have what the check
  // refuses, as an example of it.
  absl::FunctionRef<bool(std::string_view path)> reads;
};

// Every check. A project has a new one of this list with its next pin.
std::vector<SourceCheck> Checks() {
  return {
      SourceCheck{.name = kAbslPrefixedStatusMacros,
                  .run = AbslPrefixedStatusMacros,
                  .reads = IsReadByChecks},
      SourceCheck{.name = kAbslStdAliases,
                  .run = AbslStdAliases,
                  .reads = IsReadByChecks},
      SourceCheck{.name = kAsciiOnly, .run = AsciiOnly, .reads = IsAny},
      SourceCheck{
          .name = kCodeAfterMain, .run = CodeAfterMain, .reads = IsPython},
      SourceCheck{.name = kConfessionComments,
                  .run = ConfessionComments,
                  .reads = IsCode},
      SourceCheck{
          .name = kDebugLogging, .run = DebugLogging, .reads = IsReadByChecks},
      SourceCheck{
          .name = kDuplicateTests, .run = DuplicateTests, .reads = IsTest},
      SourceCheck{.name = kEnvironmentVariables,
                  .run = EnvironmentVariables,
                  .reads = IsAnyProgram},
      SourceCheck{.name = kErrnoOutsideWrappers,
                  .run = ErrnoOutsideWrappers,
                  .reads = IsOurCxx},
      SourceCheck{.name = kFirstPersonInDocs,
                  .run = FirstPersonInDocs,
                  .reads = IsReferencePage},
      SourceCheck{
          .name = kFixedArrays, .run = FixedArrays, .reads = IsProductCode},
      SourceCheck{.name = kGuaranteesProved,
                  .run = GuaranteesProved,
                  .reads = IsBuildOrBzl},
      SourceCheck{.name = kLongCommentBlocks,
                  .run = LongCommentBlocks,
                  .reads = HasKnownComments},
      SourceCheck{
          .name = kLongLines, .run = LongLines, .reads = IsWrappedByHand},
      SourceCheck{
          .name = kMarkdownForm, .run = MarkdownForm, .reads = IsMarkdown},
      SourceCheck{
          .name = kNeighbourTests, .run = NeighbourTests, .reads = IsTest},
      SourceCheck{.name = kNoTestOnlyComments,
                  .run = NoTestOnlyComments,
                  .reads = IsProductCodeButTools},
      SourceCheck{.name = kNodeHashWithoutReason,
                  .run = NodeHashWithoutReason,
                  .reads = IsReadByChecks},
      SourceCheck{.name = kNodiscardOnStatus,
                  .run = NodiscardOnStatus,
                  .reads = IsReadByChecks},
      SourceCheck{.name = kProofListsLast,
                  .run = ProofListsLast,
                  .reads = IsBuildOrBzl},
      SourceCheck{
          .name = kPythonFrozen, .run = PythonFrozen, .reads = MayAddPython},
      SourceCheck{.name = kRepositoryRulesReproducible,
                  .run = RepositoryRulesReproducible,
                  .reads = IsBzl},
      SourceCheck{.name = kSharedOwnershipWithoutReason,
                  .run = SharedOwnershipWithoutReason,
                  .reads = IsReadByChecks},
      SourceCheck{
          .name = kShellInTheTree, .run = ShellInTheTree, .reads = IsAny},
      SourceCheck{
          .name = kShellSleeps, .run = ShellSleeps, .reads = IsOurScript},
      SourceCheck{.name = kShrinkOnlyMarkers,
                  .run = ShrinkOnlyMarkers,
                  .reads = MayBeList},
      SourceCheck{.name = kSplitCodeSpans,
                  .run = SplitCodeSpans,
                  .reads = IsOurMarkdown},
      SourceCheck{.name = kStepNumbersInComments,
                  .run = StepNumbersInComments,
                  .reads = HasKnownComments},
      SourceCheck{.name = kTimeVerdicts,
                  .run = TimeVerdictsExplained,
                  .reads = IsOurVerdictCode},
      SourceCheck{.name = kUnsafeBufferPragma,
                  .run = UnsafeBufferPragma,
                  .reads = IsReadByChecks},
      SourceCheck{.name = kUnseededRandom,
                  .run = UnseededRandom,
                  .reads = IsOurProgram},
      SourceCheck{.name = kVariantTests, .run = VariantTests, .reads = IsTest},
      SourceCheck{.name = kWaitTimeouts,
                  .run = WaitTimeoutsExplained,
                  .reads = IsOurCompiledCode},
      SourceCheck{.name = kWaitingLoops,
                  .run = WaitingLoopsExcused,
                  .reads = HasKnownLoops},
  };
}

}  // namespace

bool IsReadByChecks(std::string_view path) {
  return path.ends_with(".cc") || path.ends_with(".h") || path.ends_with(".c");
}

std::vector<Refusal> SourceChecks(std::string_view path, std::string_view text,
                                  const std::vector<Exception> &exceptions) {
  if (IsTestData(path)) return {};
  std::vector<Refusal> refusals;
  for (const SourceCheck &check : Checks()) {
    std::vector<Refusal> found;
    if (check.reads(path)) found = check.run(path, text);
    absl::c_move(
        AfterExceptions(check.name, path, std::move(found), exceptions),
        std::back_inserter(refusals));
  }
  return refusals;
}

}  // namespace groundrules
