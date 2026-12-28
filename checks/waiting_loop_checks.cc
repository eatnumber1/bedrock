// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/waiting_loop_checks.h"

#include <string>
#include <string_view>
#include <vector>

#include "absl/base/no_destructor.h"
#include "absl/strings/str_cat.h"
#include "checks/comment_text.h"
#include "checks/source_tree.h"
#include "checks/waiting_loops.h"
#include "groundrules/refusal.h"
#include "re2/re2.h"

namespace groundrules {
namespace {

constexpr Rule kNoRetryLoops("docs/rules/style/no-retry-loops.md");

bool IsShell(std::string_view path) {
  return path.ends_with(".sh") || path.ends_with(".sh.tpl") ||
         BaseName(path) == "init";
}

// Whether the comment `text` excuses `loop`.
bool Excuses(std::string_view text, const WaitingLoop &loop) {
  static const absl::NoDestructor<RE2> kExcuse(
      R"(retry loop approved,\s*russ,\s*20\d\d-\d\d-\d\d|\bunknowable:\s*\S)");
  static const absl::NoDestructor<RE2> kCannotSignal(
      R"(\bcannot signal:\s*\S)");
  return RE2::PartialMatch(text, *kExcuse) ||
         (!loop.counts_attempts && RE2::PartialMatch(text, *kCannotSignal));
}

// Whether a comment inside `loop`, or in the lines of comment directly above
// it, excuses it.
bool IsExcused(const WaitingLoop &loop, const CommentLines &comments) {
  auto inside = comments.lower_bound(loop.first_line);
  for (auto line = inside;
       line != comments.end() && line->first <= loop.last_line; ++line) {
    if (Excuses(line->second.text, loop)) return true;
  }
  for (int above = loop.first_line - 1;; --above) {
    auto line = comments.find(above);
    if (line == comments.end() || !line->second.alone) return false;
    if (Excuses(line->second.text, loop)) return true;
  }
}

std::vector<WaitingLoop> LoopsOf(std::string_view path, std::string_view name,
                                 std::string_view text) {
  std::string code = CodeOf(name, text);
  if (IsShell(path)) {
    return ShellWaitingLoops(code, WithoutCommentsOf(name, text));
  }
  if (path.ends_with(".py")) return PythonWaitingLoops(code);
  return CxxWaitingLoops(code);
}

Refusal OfLoop(std::string_view path, const WaitingLoop &loop) {
  std::string_view what = "counts attempts (a retry budget)";
  if (loop.sleeps) {
    what = loop.counts_attempts
               ? "sleeps (a timer) and counts attempts (a retry budget)"
               : "sleeps (a timer)";
  }
  return {
      Phrase::About(absl::StrCat(path, ":", loop.first_line), "loop ", what),
      Phrase("wait on the event instead; a loop that must stay says why in a "
             "comment on it: `retry loop approved, russ, YYYY-MM-DD: WHY` in "
             "russ's words, `unknowable: SOURCE`, or, if it only sleeps, "
             "`cannot signal: WHAT` and what the interval bounds"),
      kNoRetryLoops};
}

}  // namespace

bool HasKnownLoops(std::string_view path) {
  return IsShell(path) || IsCxxFile(path) || path.ends_with(".c") ||
         path.ends_with(".py");
}

std::vector<Refusal> WaitingLoopsExcused(std::string_view path,
                                         std::string_view text) {
  // The language is read off the name.
  std::string_view name = IsShell(path) ? "script.sh" : path;
  std::vector<WaitingLoop> loops = LoopsOf(path, name, text);
  if (loops.empty()) return {};
  CommentLines comments = ReadComments(name, text);
  std::vector<Refusal> refusals;
  for (const WaitingLoop &loop : loops) {
    if (!IsExcused(loop, comments)) refusals.push_back(OfLoop(path, loop));
  }
  return refusals;
}

}  // namespace groundrules
