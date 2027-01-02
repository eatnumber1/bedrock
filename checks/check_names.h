// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The name of each check, by which a project's list of exceptions knows it.
#ifndef GROUNDRULES_CHECKS_CHECK_NAMES_H_
#define GROUNDRULES_CHECKS_CHECK_NAMES_H_

#include <string_view>
#include <vector>

namespace groundrules {

inline constexpr std::string_view kAbslPrefixedStatusMacros =
    "absl_prefixed_status_macros";
inline constexpr std::string_view kAbslStdAliases = "absl_std_aliases";
inline constexpr std::string_view kAsciiOnly = "ascii_only";
inline constexpr std::string_view kBazelFormat = "bazel_format";
inline constexpr std::string_view kBinaryFiles = "binary_files";
inline constexpr std::string_view kCitedFiles = "cited_files";
inline constexpr std::string_view kCodeAfterMain = "code_after_main";
inline constexpr std::string_view kCommentNames = "comment_names";
inline constexpr std::string_view kConfessionComments = "confession_comments";
inline constexpr std::string_view kDebugLogging = "debug_logging";
inline constexpr std::string_view kDuplicateTests = "duplicate_tests";
inline constexpr std::string_view kEnvironmentVariables =
    "environment_variables";
inline constexpr std::string_view kErrnoOutsideWrappers =
    "errno_outside_wrappers";
inline constexpr std::string_view kExplicitTestTier = "explicit_test_tier";
inline constexpr std::string_view kFailTakesRefusals = "fail_takes_refusals";
inline constexpr std::string_view kFirstPersonInDocs = "first_person_in_docs";
inline constexpr std::string_view kFixedArrays = "fixed_arrays";
inline constexpr std::string_view kGuaranteesProved = "guarantees_proved";
inline constexpr std::string_view kKernelCitationForm = "kernel_citation_form";
inline constexpr std::string_view kLongCommentBlocks = "long_comment_blocks";
inline constexpr std::string_view kLongLines = "long_lines";
inline constexpr std::string_view kMarkdownForm = "markdown_form";
inline constexpr std::string_view kModulePins = "module_pins";
inline constexpr std::string_view kNeighbourTests = "neighbour_tests";
inline constexpr std::string_view kNoTestOnlyComments = "no_test_only_comments";
inline constexpr std::string_view kNoTestonlyFriends = "no_testonly_friends";
inline constexpr std::string_view kNodeHashWithoutReason =
    "node_hash_without_reason";
inline constexpr std::string_view kNodiscardOnStatus = "nodiscard_on_status";
inline constexpr std::string_view kProofListsLast = "proof_lists_last";
inline constexpr std::string_view kPythonFrozen = "python_frozen";
inline constexpr std::string_view kRefusalClause = "refusal_clause";
inline constexpr std::string_view kRepoEnvLines = "repo_env_lines";
inline constexpr std::string_view kRepoLineCitations = "repo_line_citations";
inline constexpr std::string_view kRepositoryRulesReproducible =
    "repository_rules_reproducible";
inline constexpr std::string_view kRuleLinks = "rule_links";
inline constexpr std::string_view kSharedOwnershipWithoutReason =
    "shared_ownership_without_reason";
inline constexpr std::string_view kShellInRules = "shell_in_rules";
inline constexpr std::string_view kShellInTheTree = "shell_in_the_tree";
inline constexpr std::string_view kShellSleeps = "shell_sleeps";
inline constexpr std::string_view kShrinkOnlyMarkers = "shrink_only_markers";
inline constexpr std::string_view kSourceChecksOn = "source_checks_on";
inline constexpr std::string_view kSpdxLicenses = "spdx_licenses";
inline constexpr std::string_view kSplitCodeSpans = "split_code_spans";
inline constexpr std::string_view kStepNumbersInComments =
    "step_numbers_in_comments";
inline constexpr std::string_view kStyleFindingsLast = "style_findings_last";
inline constexpr std::string_view kThirdPartyReadmes = "third_party_readmes";
inline constexpr std::string_view kTimeVerdicts = "time_verdicts";
inline constexpr std::string_view kTotwCitations = "totw_citations";
inline constexpr std::string_view kTwinTests = "twin_tests";
inline constexpr std::string_view kUncachedTests = "uncached_tests";
inline constexpr std::string_view kUnrunTests = "unrun_tests";
inline constexpr std::string_view kUnsafeBufferPragma = "unsafe_buffer_pragma";
inline constexpr std::string_view kUnseededRandom = "unseeded_random";
inline constexpr std::string_view kVariantTests = "variant_tests";
inline constexpr std::string_view kWaitTimeouts = "wait_timeouts";
inline constexpr std::string_view kWaitingLoops = "waiting_loops";
inline constexpr std::string_view kWarningSuppressions = "warning_suppressions";

inline std::vector<std::string_view> CheckNames() {
  return {kAbslPrefixedStatusMacros,
          kAbslStdAliases,
          kAsciiOnly,
          kBazelFormat,
          kBinaryFiles,
          kCitedFiles,
          kCodeAfterMain,
          kCommentNames,
          kConfessionComments,
          kDebugLogging,
          kDuplicateTests,
          kEnvironmentVariables,
          kErrnoOutsideWrappers,
          kExplicitTestTier,
          kFailTakesRefusals,
          kFirstPersonInDocs,
          kFixedArrays,
          kGuaranteesProved,
          kKernelCitationForm,
          kLongCommentBlocks,
          kLongLines,
          kMarkdownForm,
          kModulePins,
          kNeighbourTests,
          kNoTestOnlyComments,
          kNoTestonlyFriends,
          kNodeHashWithoutReason,
          kNodiscardOnStatus,
          kProofListsLast,
          kPythonFrozen,
          kRefusalClause,
          kRepoEnvLines,
          kRepoLineCitations,
          kRepositoryRulesReproducible,
          kRuleLinks,
          kSharedOwnershipWithoutReason,
          kShellInRules,
          kShellInTheTree,
          kShellSleeps,
          kShrinkOnlyMarkers,
          kSourceChecksOn,
          kSpdxLicenses,
          kSplitCodeSpans,
          kStepNumbersInComments,
          kStyleFindingsLast,
          kThirdPartyReadmes,
          kTimeVerdicts,
          kTotwCitations,
          kTwinTests,
          kUncachedTests,
          kUnrunTests,
          kUnsafeBufferPragma,
          kUnseededRandom,
          kVariantTests,
          kWaitTimeouts,
          kWaitingLoops,
          kWarningSuppressions};
}

// The checks of which a project's list can let nothing be broken, and which it
// cannot turn off.
inline std::vector<std::string_view> ChecksWithoutExceptions() {
  return {kAbslPrefixedStatusMacros};
}

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_CHECK_NAMES_H_
