// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/wait_timeout_checks.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/no_destructor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "checks/comment_text.h"
#include "groundrules/refusal.h"
#include "re2/re2.h"
#include "tools/style/cxx_text.h"

namespace groundrules {
namespace {

constexpr Rule kNoTimers("docs/rules/style/no-timers.md");

// A function whose argument at `timeout`, from 0, ends its wait.
struct TimedWait {
  std::string_view name;
  size_t timeout = 0;
};

// Chosen: no index of an argument. poll has two forms, ours of a span and that
// of the system, and in both the timeout is last, as it is in Abseil's waits.
constexpr size_t kLast = std::string_view::npos;

// Where each takes it is in its manual page: poll(2), epoll_wait(2), select(2),
// recvmmsg(2), semop(2), sigwaitinfo(2), mq_send(3), mq_receive(3) and those of
// liburing.
constexpr auto kTimedWaits = std::to_array<TimedWait>({
    {.name = "epoll_pwait", .timeout = 3},
    {.name = "epoll_pwait2", .timeout = 3},
    {.name = "epoll_wait", .timeout = 3},
    {.name = "io_uring_prep_link_timeout", .timeout = 1},
    {.name = "io_uring_prep_timeout", .timeout = 1},
    {.name = "io_uring_submit_and_wait_timeout", .timeout = 3},
    {.name = "io_uring_wait_cqe_timeout", .timeout = 2},
    {.name = "io_uring_wait_cqes", .timeout = 3},
    {.name = "mq_timedreceive", .timeout = 4},
    {.name = "mq_timedsend", .timeout = 4},
    {.name = "poll", .timeout = kLast},
    {.name = "ppoll", .timeout = 2},
    {.name = "pselect", .timeout = 4},
    {.name = "recvmmsg", .timeout = 4},
    {.name = "select", .timeout = 4},
    {.name = "semtimedop", .timeout = 3},
    {.name = "sigtimedwait", .timeout = 2},
});

// Which argument of `name` is a timeout, or nullopt if `name` is no wait.
std::optional<size_t> TimeoutArgument(std::string_view name) {
  if (name.ends_with("WithTimeout") || name.ends_with("WithDeadline")) {
    return kLast;
  }
  const auto *wait = absl::c_find_if(
      kTimedWaits, [&](const TimedWait &known) { return known.name == name; });
  if (wait == kTimedWaits.end()) return std::nullopt;
  return wait->timeout;
}

// The arguments that `list`, the inside of a call's parentheses, holds.
std::vector<std::string_view> Arguments(std::string_view list) {
  std::vector<std::string_view> arguments;
  int depth = 0;
  size_t start = 0;
  for (size_t at = 0; at < list.size(); ++at) {
    if (absl::StrContains("({[", list[at])) ++depth;
    if (absl::StrContains(")}]", list[at])) --depth;
    if (list[at] == ',' && depth == 0) {
      arguments.push_back(list.substr(start, at - start));
      start = at + 1;
    }
  }
  arguments.push_back(list.substr(start));
  return arguments;
}

// Whether a wait with this `timeout` ends at once or by its event alone.
bool IsNoTimeout(std::string_view timeout) {
  static const absl::NoDestructor<RE2> kNone(
      R"(\s*(?:|0|-1|nullptr|NULL|(?:absl::)?(?:Zero|Infinite)Duration\(\)|)"
      R"((?:absl::)?Infinite(?:Future|Past)\(\))\s*)");
  return RE2::FullMatch(timeout, *kNone);
}

// Whether `before`, the code before a name and its parenthesis, makes them a
// call: a declaration has a type there, and a system call has no object.
bool IsCall(std::string_view before, std::string_view name) {
  static const absl::NoDestructor<RE2> kQualified(R"((?:\w*\s*::\s*)+$)");
  static const absl::NoDestructor<RE2> kObject(R"((?:\.|->)\s*$)");
  static const absl::NoDestructor<RE2> kKeyword(
      R"(\b(?:return|co_return|co_await|co_yield|else|do|case|throw)\s*$)");
  static const absl::NoDestructor<RE2> kType(
      R"((?:\w\s*|[^-]>\s*|\w\s*[*&]+\s*)$)");
  // A type may be qualified, and its last word is no part of the call's name.
  std::string code(before.substr(before.find_last_of(";{}") + 1));
  if (RE2::PartialMatch(code, *kObject)) {
    return name.ends_with("WithTimeout") || name.ends_with("WithDeadline");
  }
  RE2::Replace(&code, *kQualified, "");
  if (RE2::PartialMatch(code, *kKeyword)) return true;
  return !RE2::PartialMatch(code, *kType);
}

// A part of the code that can end a wait by the clock.
struct Use {
  std::string_view name;
  size_t begin = 0;
  size_t end = 0;
};

// The use that `name` at `begin` of `code` is, or nullopt.
std::optional<Use> UseAt(std::string_view code, std::string_view name,
                         size_t begin) {
  static const absl::NoDestructor<RE2> kOption(
      "IORING_OP_(?:LINK_)?TIMEOUT|SO_(?:RCV|SND)TIMEO");
  size_t after = begin + name.size();
  Use use = {.name = name, .begin = begin, .end = after};
  if (RE2::FullMatch(name, *kOption)) return use;
  std::optional<size_t> timeout = TimeoutArgument(name);
  if (!timeout.has_value()) return std::nullopt;
  size_t open = code.find_first_not_of(" \t\n", after);
  if (open == std::string_view::npos || code[open] != '(') return std::nullopt;
  if (!IsCall(code.substr(0, begin), name)) return std::nullopt;
  use.end = dcfs::ClosingOffset(code, open, '(', ')').value_or(code.size());
  std::vector<std::string_view> arguments =
      Arguments(code.substr(open + 1, use.end - open - 1));
  size_t which = std::min(*timeout, arguments.size() - 1);
  if (IsNoTimeout(arguments[which])) return std::nullopt;
  return use;
}

int LineOf(std::string_view code, size_t at) {
  return static_cast<int>(absl::c_count(code.substr(0, at), '\n')) + 1;
}

// Where the statement around `at` begins.
size_t StatementBegin(std::string_view code, size_t at) {
  size_t begin = code.substr(0, at).find_last_of(";{}");
  begin = begin == std::string_view::npos ? 0 : begin + 1;
  while (begin < at &&
         absl::ascii_isspace(static_cast<unsigned char>(code[begin]))) {
    ++begin;
  }
  return begin;
}

bool SaysWhy(std::string_view comment) {
  static const absl::NoDestructor<RE2> kWhy(
      R"(\b(?:cannot signal|unknowable):\s*\S|)"
      R"(\b[Tt]he caller's (?:timeout|deadline)\b)");
  return RE2::PartialMatch(comment, *kWhy);
}

// Whether a comment in the lines `first` to `last`, or in the lines of comment
// directly above them, says why the wait may end by the clock.
bool IsExplained(const CommentLines &comments, int first, int last) {
  for (auto line = comments.lower_bound(first);
       line != comments.end() && line->first <= last; ++line) {
    if (SaysWhy(line->second.text)) return true;
  }
  for (int above = first - 1;; --above) {
    auto line = comments.find(above);
    if (line == comments.end() || !line->second.alone) return false;
    if (SaysWhy(line->second.text)) return true;
  }
}

}  // namespace

std::vector<Refusal> WaitTimeoutsExplained(std::string_view path,
                                           std::string_view text) {
  static const absl::NoDestructor<RE2> kName(R"(\b([A-Za-z_]\w*))");
  std::string blanked = dcfs::CodeText(text);
  std::string_view code = blanked;
  CommentLines comments = ReadComments(path, text);
  std::vector<Refusal> refusals;
  std::string_view rest = code;
  std::string_view name;
  while (RE2::FindAndConsume(&rest, *kName, &name)) {
    std::optional<Use> use =
        UseAt(code, name, code.size() - rest.size() - name.size());
    if (!use.has_value() ||
        IsExplained(comments, LineOf(code, StatementBegin(code, use->begin)),
                    LineOf(code, use->end))) {
      continue;
    }
    refusals.emplace_back(
        Phrase::About(absl::StrCat(path, ":", LineOf(code, use->begin)),
                      "a timeout can end this ", use->name,
                      ", and no comment says why"),
        Phrase("wait on the event with no timeout; if a timeout must stay, say "
               "why in a comment on it: `cannot signal: WHAT` and what the "
               "time bounds, `unknowable: SOURCE`, or that it is \"the "
               "caller's timeout\""),
        kNoTimers);
  }
  return refusals;
}

}  // namespace groundrules
