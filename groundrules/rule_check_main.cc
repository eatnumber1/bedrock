// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Checks the rule files (groundrules/rule_check.h):
//
//   rule_check [--without=LEFT_OUT] WORDS... FILE...
//
// Each WORDS is a word list, a file whose name ends in .txt: the shared one,
// docs/rules/words.txt, and one of the project's own if it needs more words.
// LEFT_OUT names the shared rules that the project leaves out
// (groundrules/left_out.h). They are not read, so that a rule of the project
// may contradict one.
//
// The exit code is 0 if nothing is refused, 3 if a rule is, and 2 if the check
// could not be made.

#include <fcntl.h>

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/flags/flag.h"
#include "absl/flags/parse.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_format.h"
#include "bedrock/fd.h"
#include "bedrock/status.h"
#include "bedrock/subprocess.h"
#include "bedrock/syscalls.h"
#include "groundrules/left_out.h"
#include "groundrules/refusal.h"
#include "groundrules/rule_check.h"
#include "groundrules/rule_language.h"

// NOLINTBEGIN(misc-use-internal-linkage): the flag objects ABSL_FLAG defines
// are looked up by name from other translation units.
ABSL_FLAG(std::string, without, "",
          "a file that names the shared rules to leave out");
// NOLINTEND(misc-use-internal-linkage)

namespace {

// The exit codes: a rule is refused, and the check could not be made.
constexpr int kRefused = 3;
constexpr int kNoVerdict = 2;

absl::StatusOr<std::string> ReadFile(std::string_view path) {
  ASSIGN_OR_RETURN(bedrock::FileDescriptor fd,
                   bedrock::syscalls::open(path, O_RDONLY));
  return bedrock::ReadAll(fd);
}

absl::StatusOr<std::vector<groundrules::Refusal>> Check(
    std::span<const std::string> arguments) {
  std::vector<groundrules::WordList::File> word_lists;
  while (!arguments.empty() && absl::EndsWith(arguments[0], ".txt")) {
    ASSIGN_OR_RETURN(std::string words, ReadFile(arguments[0]));
    word_lists.push_back({.path = arguments[0], .contents = std::move(words)});
    arguments = arguments.subspan(1);
  }
  if (word_lists.empty() || arguments.empty()) {
    return bedrock::InvalidArgumentErrorBuilder()
           << "usage: rule_check WORDS... FILE...";
  }
  ASSIGN_OR_RETURN(groundrules::WordList words,
                   groundrules::WordList::ParseFiles(word_lists));

  groundrules::LeftOut left_out;
  if (std::string path = absl::GetFlag(FLAGS_without); !path.empty()) {
    ASSIGN_OR_RETURN(std::string text, ReadFile(path));
    ASSIGN_OR_RETURN(left_out, groundrules::ParseLeftOut(text),
                     _.SetPrepend() << path << ": ");
  }

  std::vector<groundrules::RuleSource> files;
  for (const std::string &path : arguments) {
    // A shared rule has the directory of its module before docs/rules.
    size_t start = path.rfind("/docs/rules/");
    if (start != std::string::npos &&
        left_out.contains(path.substr(start + 1))) {
      continue;
    }
    ASSIGN_OR_RETURN(std::string contents, ReadFile(path));
    files.push_back({.path = path, .contents = std::move(contents)});
  }
  return groundrules::CheckRules(files, words);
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
  absl::StatusOr<std::vector<groundrules::Refusal>> refusals =
      Check(std::span<const std::string>(arguments).subspan(1));
  if (!refusals.ok()) {
    absl::FPrintF(stderr, "rule_check: %s\n", refusals.status().ToString());
    return kNoVerdict;
  }
  absl::PrintF("%s", groundrules::Report(*refusals));
  return refusals->empty() ? 0 : kRefused;
}
