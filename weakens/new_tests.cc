// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "weakens/new_tests.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/no_destructor.h"
#include "absl/container/btree_set.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/strings/str_split.h"
#include "bedrock/status.h"
#include "checks/test_cases.h"
#include "groundrules/refusal.h"
#include "re2/re2.h"
#include "tools/style/cxx_text.h"
#include "weakens/command_runner.h"

namespace groundrules {
namespace {

constexpr Rule kProofsInsteadOfTests(
    "docs/rules/style/proofs-instead-of-tests.md");

std::string NameOf(const TestCase &test) {
  return absl::StrCat(test.suite, ".", test.name);
}

// What makes a case the one that another file had under another name. An empty
// body is like every other, so it is nobody's.
struct Known {
  absl::btree_set<std::string> names;
  absl::btree_set<std::vector<std::string>> bodies;

  void Add(const TestCase &test) {
    names.insert(NameOf(test));
    if (!test.tokens.empty()) bodies.insert(test.tokens);
  }
  bool Has(const TestCase &test) const {
    return names.contains(NameOf(test)) || bodies.contains(test.tokens);
  }
};

// The cases that the files have before the range and lack after it.
Known LostCases(const std::vector<ChangedFile> &files) {
  Known lost;
  for (const ChangedFile &file : files) {
    absl::btree_set<std::string> kept;
    for (const TestCase &test : ReadTestCases(file.after)) {
      kept.insert(NameOf(test));
    }
    for (const TestCase &test : ReadTestCases(file.before)) {
      if (!kept.contains(NameOf(test))) lost.Add(test);
    }
  }
  return lost;
}

// The comments of a file that can give a reason.
class Reasons {
 public:
  explicit Reasons(std::string_view text)
      : lines_(absl::StrSplit(text, '\n')),
        code_(absl::StrSplit(dcfs::CodeText(text), '\n')) {
    auto include = absl::c_find_if(code_, [](std::string_view line) {
      return line.starts_with("#include");
    });
    for_the_file_ = include != code_.end() &&
                    SaysWhyNoProof(CommentsOf(
                        0, static_cast<size_t>(include - code_.begin())));
  }

  // Whether the case on `line`, from 1, has a reason.
  bool HaveOneFor(int line) const {
    size_t end = static_cast<size_t>(line) - 1;
    size_t begin = end;
    while (begin > 0 && IsComment(begin - 1)) --begin;
    return for_the_file_ || SaysWhyNoProof(CommentsOf(begin, end));
  }

 private:
  // Whether a line has a comment and no code.
  bool IsComment(size_t at) const {
    return absl::StripAsciiWhitespace(code_[at]).empty() &&
           !absl::StripAsciiWhitespace(lines_[at]).empty();
  }

  // The lines of comments from `begin` to before `end`.
  std::string CommentsOf(size_t begin, size_t end) const {
    std::string text;
    for (size_t at = begin; at < end; ++at) {
      if (IsComment(at)) absl::StrAppend(&text, lines_[at], "\n");
    }
    return text;
  }

  std::vector<std::string> lines_;
  std::vector<std::string> code_;
  bool for_the_file_ = false;
};

// What git prints for `argv`.
absl::StatusOr<std::string> Printed(CommandRunner &runner,
                                    const std::vector<std::string> &argv) {
  ASSIGN_OR_RETURN(CommandResult result, runner.Run(argv));
  if (result.exit_code != 0) {
    return bedrock::InternalErrorBuilder()
           << "`" << absl::StrJoin(argv, " ") << "` exit " << result.exit_code
           << ": " << result.output;
  }
  return std::move(result.output);
}

// What git calls a tree without files (`git hash-object -t tree /dev/null`).
constexpr std::string_view kEmptyTree =
    "4b825dc642cb6eb9a060e54bf8d69288fbee4904";

// The parent of `commit`, or the empty tree if it is the first of a history.
absl::StatusOr<std::string> Before(CommandRunner &runner,
                                   std::string_view commit) {
  // The commit itself and then its parents.
  ASSIGN_OR_RETURN(std::string listed,
                   Printed(runner, {"git", "rev-list", "--parents", "-n", "1",
                                    std::string(commit)}));
  std::vector<std::string> ids = absl::StrSplit(
      absl::StripTrailingAsciiWhitespace(listed), ' ', absl::SkipEmpty());
  return ids.size() > 1 ? ids[1] : std::string(kEmptyTree);
}

bool IsCxx(std::string_view path) {
  static const absl::NoDestructor<RE2> kCxx(R"(.*\.(cc|cpp|h|hpp|inc))");
  return RE2::FullMatch(path, *kCxx);
}

}  // namespace

bool SaysWhyNoProof(std::string_view comment) {
  static const absl::NoDestructor<RE2> kNoProof(R"((?i)\bno[\s/*]+proof\b)");
  static const absl::NoDestructor<RE2> kTried(R"((?i)\btried\b)");
  return RE2::PartialMatch(comment, *kNoProof) &&
         RE2::PartialMatch(comment, *kTried);
}

std::vector<Refusal> NewTestsWithoutReason(
    const std::vector<ChangedFile> &files) {
  Known lost = LostCases(files);
  std::vector<Refusal> refusals;
  for (const auto &[path, before, after] : files) {
    absl::btree_set<std::string> had;
    for (const TestCase &test : ReadTestCases(before)) {
      had.insert(NameOf(test));
    }
    Reasons reasons(after);
    for (const TestCase &test : ReadTestCases(after)) {
      if (had.contains(NameOf(test)) || lost.Has(test) ||
          reasons.HaveOneFor(test.line)) {
        continue;
      }
      refusals.emplace_back(
          Phrase::About(absl::StrCat(path, ":", test.line), "the new test ",
                        NameOf(test), " does not say why it is no proof"),
          Phrase("prove it (PROVED_TEST); if that is impossible, write above "
                 "it, or above the first #include for the whole file, "
                 "`// No proof: ` with what was tried and what stopped it"),
          kProofsInsteadOfTests);
    }
  }
  return refusals;
}

absl::StatusOr<std::vector<Refusal>> CheckNewTests(CommandRunner &runner,
                                                   std::string_view first,
                                                   std::string_view base,
                                                   std::string_view last) {
  std::string before;
  if (base.empty()) {
    ASSIGN_OR_RETURN(before, Before(runner, first));
  } else {
    ASSIGN_OR_RETURN(before,
                     Printed(runner, {"git", "merge-base", std::string(base),
                                      std::string(last)}));
    before = std::string(absl::StripTrailingAsciiWhitespace(before));
  }
  ASSIGN_OR_RETURN(
      std::string listed,
      Printed(runner, {"git", "diff", "--name-status", "-z", "--no-renames",
                       before, std::string(last)}));
  // A letter and a path by turns, each with its NUL.
  std::vector<std::string> fields = absl::StrSplit(listed, '\0');
  std::vector<ChangedFile> files;
  for (size_t at = 0; at + 1 < fields.size(); at += 2) {
    const std::string &status = fields[at];
    ChangedFile file = {.path = fields[at + 1]};
    if (!IsCxx(file.path)) continue;
    if (status != "A") {
      ASSIGN_OR_RETURN(file.before,
                       Printed(runner, {"git", "show",
                                        absl::StrCat(before, ":", file.path)}));
    }
    if (status != "D") {
      ASSIGN_OR_RETURN(
          file.after,
          Printed(runner, {"git", "show", absl::StrCat(last, ":", file.path)}));
    }
    files.push_back(std::move(file));
  }
  return NewTestsWithoutReason(files);
}

}  // namespace groundrules
