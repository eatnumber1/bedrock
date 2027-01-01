// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// A report of the rules as logic (groundrules/rule_logic.h): reads the rule
// files and the examples, asks Z3 about them, and writes a plain-text report
// (groundrules/rule_report.h).
//
//   rule_logic_report --z3=PATH --examples=FILE --output=FILE WORDS... RULE...
//
// Each WORDS is a word list, a file whose name ends in .txt. Each RULE is a
// rule file, docs/rules/<topic>/<name>.md, and a file with a `source:` is not
// read. A sentence that cannot be read is listed in the report, not an error.
//
// The exit code is 0 if the report was made, whatever it says, so that there is
// a report to read when //groundrules:rule_logic_rules_test fails for a finding.
// It is 2 if the report could not be made.

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/flags/flag.h"
#include "absl/flags/parse.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_format.h"
#include "bedrock/status.h"
#include "bedrock/whole_file.h"
#include "groundrules/rule_examples.h"
#include "groundrules/rule_load.h"
#include "groundrules/rule_logic.h"
#include "groundrules/rule_report.h"
#include "groundrules/rule_solver.h"

// NOLINTBEGIN(misc-use-internal-linkage): the flag objects ABSL_FLAG defines
// are looked up by name from other translation units.
ABSL_FLAG(std::string, z3, "", "the Z3 program that answers the questions");
ABSL_FLAG(std::string, examples, "", "the file of examples (rule_examples.h)");
ABSL_FLAG(std::string, output, "", "the file that the report is written to");
ABSL_FLAG(int, threads, 4, "how many questions are asked at once");
// NOLINTEND(misc-use-internal-linkage)

namespace {

// The exit code when the report could not be made.
constexpr int kNoReport = 2;

absl::Status Run(std::span<const std::string> arguments) {
  std::string z3 = absl::GetFlag(FLAGS_z3);
  std::string examples_path = absl::GetFlag(FLAGS_examples);
  std::string output_path = absl::GetFlag(FLAGS_output);
  if (z3.empty() || examples_path.empty() || output_path.empty()) {
    return bedrock::InvalidArgumentErrorBuilder()
           << "usage: rule_logic_report --z3=PATH --examples=FILE "
              "--output=FILE WORDS... RULE...";
  }

  size_t words_end = 0;
  while (words_end < arguments.size() &&
         absl::EndsWith(arguments[words_end], ".txt")) {
    ++words_end;
  }
  if (words_end == 0) {
    return bedrock::InvalidArgumentErrorBuilder()
           << "the word lists come first: WORDS... must end in .txt";
  }
  ASSIGN_OR_RETURN(groundrules::LoadedRules loaded,
                   groundrules::LoadRules(arguments.first(words_end),
                                          arguments.subspan(words_end)));

  ASSIGN_OR_RETURN(std::string examples_text,
                   bedrock::ReadFileToString(examples_path));
  ASSIGN_OR_RETURN(std::vector<groundrules::NamedExample> examples,
                   groundrules::ParseExamples(examples_text, loaded.words),
                   _.SetPrepend() << examples_path << ": ");

  groundrules::RuleSolver solver(std::move(z3));
  groundrules::RuleLogic logic(loaded.rules, loaded.words, solver,
                               absl::GetFlag(FLAGS_threads));
  groundrules::RuleReport report;
  report.sentences_read = static_cast<int>(loaded.rules.size());
  report.not_read = std::move(loaded.not_read);
  ASSIGN_OR_RETURN(std::vector<groundrules::Finding> contradictions,
                   logic.Contradictions());
  ASSIGN_OR_RETURN(std::vector<groundrules::Finding> redundancies,
                   logic.Redundancies());
  report.findings = std::move(contradictions);
  report.findings.insert(report.findings.end(), redundancies.begin(),
                        redundancies.end());
  for (const std::string &entry : logic.NotRead()) {
    report.not_read.push_back(entry);
  }
  std::vector<groundrules::Example> judged;
  judged.reserve(examples.size());
  for (const groundrules::NamedExample &named : examples) {
    judged.push_back(named.example);
  }
  ASSIGN_OR_RETURN(std::vector<absl::StatusOr<groundrules::ExampleResult>> all,
                   logic.JudgeAll(judged));
  for (size_t i = 0; i < examples.size(); ++i) {
    ASSIGN_OR_RETURN(groundrules::ExampleResult result, std::move(all[i]),
                     _.SetPrepend() << examples[i].line << ": ");
    report.examples.push_back(
        {.line = examples[i].line, .result = std::move(result)});
  }

  return bedrock::WriteStringToFile(output_path,
                                    groundrules::FormatReport(report));
}

}  // namespace

// The standard library throws only on allocation failure, which this tool does
// not handle (no catch: style 1.2).
// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc can escape.
int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::vector<std::string> arguments;
  for (std::string_view argument : absl::ParseCommandLine(argc, argv)) {
    arguments.emplace_back(argument);
  }
  absl::Status status = Run(std::span<const std::string>(arguments).subspan(1));
  if (!status.ok()) {
    absl::FPrintF(stderr, "rule_logic_report: %s\n", status.ToString());
    return kNoReport;
  }
  return 0;
}
