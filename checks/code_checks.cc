// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/code_checks.h"

#include <cstddef>
#include <iterator>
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
#include "checks/source_tree.h"
#include "groundrules/refusal.h"
#include "re2/re2.h"
#include "tools/style/cxx_text.h"

namespace groundrules {
namespace {

constexpr Rule kUnseededRule(
    "docs/rules/process/nonreproducible-failure-ratchet.md");

int NumberOf(size_t index) { return static_cast<int>(index) + 1; }

std::string At(std::string_view path, size_t index) {
  return absl::StrCat(path, ":", NumberOf(index));
}

// What a line of code may not hold: the first group of `pattern` is what the
// message names.
struct Banned {
  const RE2 &pattern;
  Literal what;
  Literal fix;
  Rule rule;
};

std::vector<Refusal> RefuseInCode(std::string_view path, std::string_view text,
                                  const Banned &banned) {
  std::vector<Refusal> refusals;
  std::string code = dcfs::CodeText(text);
  std::vector<std::string_view> lines = TextLines(code);
  for (size_t i = 0; i < lines.size(); ++i) {
    std::string found;
    if (!RE2::PartialMatch(lines[i], banned.pattern, &found)) continue;
    refusals.emplace_back(
        Phrase::About(At(path, i), banned.what, " (", found, ")"),
        Phrase(banned.fix), banned.rule);
  }
  return refusals;
}

// Whether a comment on the line at `index`, or in the block just above it and
// above the lines of `uses` that come before it, has a match of `reason`.
bool SaysWhy(const RE2 &reason, const CommentLines &comments,
             const std::vector<bool> &uses, size_t index) {
  auto same_line = comments.find(NumberOf(index));
  if (same_line != comments.end() &&
      RE2::PartialMatch(same_line->second.text, reason)) {
    return true;
  }
  while (index > 0 && uses[index - 1]) --index;
  while (index > 0) {
    auto above = comments.find(NumberOf(--index));
    if (above == comments.end() || !above->second.alone) return false;
    if (RE2::PartialMatch(above->second.text, reason)) return true;
  }
  return false;
}

// What may be in code only beside a comment that gives a reason. The comment
// has a match of `reason`.
struct NeedsReason {
  const RE2 &pattern;
  const RE2 &reason;
  Literal what;
  Literal fix;
  Rule rule;
};

std::vector<Refusal> RefuseWithoutReason(std::string_view path,
                                         std::string_view text,
                                         const NeedsReason &needs) {
  std::string code = dcfs::CodeText(text);
  std::vector<bool> uses;
  for (std::string_view line : TextLines(code)) {
    uses.push_back(RE2::PartialMatch(line, needs.pattern));
  }
  if (!absl::c_linear_search(uses, true)) return {};
  std::vector<Refusal> refusals;
  CommentLines comments = ReadComments(path, text);
  for (size_t i = 0; i < uses.size(); ++i) {
    if (!uses[i] || SaysWhy(needs.reason, comments, uses, i)) continue;
    refusals.emplace_back(Phrase::About(At(path, i), needs.what),
                          Phrase(needs.fix), needs.rule);
  }
  return refusals;
}

bool HasCommaOutsideBrackets(std::string_view arguments) {
  int depth = 0;
  for (char c : arguments) {
    if (absl::StrContains("([{", c)) ++depth;
    if (absl::StrContains(")]}", c)) --depth;
    if (c == ',' && depth == 0) return true;
  }
  return false;
}

// `std::vector<T> name(size);` and `std::string name(size, '\0');`. A pair of
// iterators has a comma. What is not indented is no local, and a name that
// begins with a capital is a method's.
bool IsBufferSizedOnce(std::string_view line) {
  static const absl::NoDestructor<RE2> kVector(
      R"(std::vector<.+>\s+[a-z_]\w*\((.*)\);)");
  static const absl::NoDestructor<RE2> kString(
      R"(std::string\s+\w+\(.*,\s*'\\0'\);)");
  if (!line.starts_with(' ')) return false;
  std::string_view arguments;
  return RE2::PartialMatch(line, *kString) ||
         (RE2::PartialMatch(line, *kVector, &arguments) &&
          !HasCommaOutsideBrackets(arguments));
}

bool BeginsAComment(std::string_view line) {
  line = absl::StripLeadingAsciiWhitespace(line);
  return line.starts_with('#') || line.starts_with("//") ||
         line.starts_with("/*") || line.starts_with('*');
}

// The index of the line of `code` on which a main() begins that takes the
// environment as its third parameter, or the number of lines if none does.
size_t LineOfMainWithEnvironment(std::string_view code) {
  static const absl::NoDestructor<RE2> kMain(
      R"((\bmain\s*\((?:[^(),]*,){2}[^(),]+\)))");
  std::string_view main;
  if (!RE2::PartialMatch(code, *kMain, &main)) return TextLines(code).size();
  std::string_view before = code.substr(0, code.find(main));
  return static_cast<size_t>(absl::c_count(before, '\n'));
}

// The lines of `text`, in any language, that read a source whose bytes nobody
// can say beforehand.
std::vector<Refusal> RandomSourcesRead(std::string_view path,
                                       std::string_view text) {
  static const absl::NoDestructor<RE2> kSource(
      R"((/dev/u?random\b|/proc/sys/kernel/random/uuid|\bsrand\s*\(\s*\)))");
  std::vector<Refusal> refusals;
  std::vector<std::string_view> lines = TextLines(text);
  for (size_t i = 0; i < lines.size(); ++i) {
    std::string_view found;
    if (BeginsAComment(lines[i]) ||
        !RE2::PartialMatch(lines[i].substr(0, lines[i].find(" #")), *kSource,
                           &found)) {
      continue;
    }
    refusals.emplace_back(
        Phrase::About(At(path, i),
                      "reads a source whose bytes differ in every run (", found,
                      ")"),
        Phrase("take bytes that a fixed seed makes (`testutil seedfile PATH "
               "BYTES SEED` in a guest): the same in every run"),
        kUnseededRule);
  }
  return refusals;
}

// Whether programs that are not ours set or read the variable `name`.
bool IsThirdPartyVariable(std::string_view name) {
  static const absl::NoDestructor<RE2> kName(
      // POSIX, glibc and its loader.
      "PATH|HOME|USER|TMPDIR|TZ|LD_[A-Z_]+|GLIBC_TUNABLES"
      // systemd and D-Bus.
      "|XDG_RUNTIME_DIR|DBUS_SESSION_BUS_ADDRESS"
      // What Bazel gives a test and a program that it runs.
      "|TEST_(?:TMPDIR|SRCDIR|WORKSPACE|TARGET|TIMEOUT|RUN_NUMBER|SIZE"
      "|TOTAL_SHARDS|SHARD_INDEX|SHARD_STATUS_FILE|UNDECLARED_OUTPUTS_DIR"
      "|UNDECLARED_OUTPUTS_ANNOTATIONS_DIR|LOGSPLITTER_OUTPUT_FILE"
      "|PREMATURE_EXIT_FILE|WARNINGS_OUTPUT_FILE"
      "|INFRASTRUCTURE_FAILURE_FILE)"
      "|TESTBRIDGE_TEST_ONLY|XML_OUTPUT_FILE|COVERAGE_DIR"
      "|BUILD_WORK(?:SPACE|ING)_DIRECTORY|RUNFILES_(?:DIR|MANIFEST_FILE)"
      // gtest, LLVM, SQLite, Java, e2fsprogs, GitHub and Claude Code.
      "|GTEST_[A-Z_]+|LLVM_PROFILE_FILE|[A-Z]+SAN_OPTIONS|SQLITE_TMPDIR"
      "|JAVA_HOME|MKE2FS_CONFIG|GITHUB_[A-Z_]+|CLAUDE_PROJECT_DIR");
  return RE2::FullMatch(name, *kName);
}

// The first variable that `line` names and third-party code does not have, as
// in env.Get("A"), environment["A"], RequiredVariable("A") and getenv("A").
// Empty if it names only others, and nullopt if it names none.
std::optional<std::string> OwnVariableIn(std::string_view line) {
  static const absl::NoDestructor<RE2> kByName(
      R"re((?:\w*(?:[Ee]nv|[Vv]ariable)\w*(?:\(\))?)re"
      R"re((?:(?:->|\.)(?:Get|get|find|at|contains|count))?\s*[(\[])re"
      R"re(|(?:Get|Value|Lookup|Find|Setting|Or)\w*\(\*?\w*[Ee]nv\w*,))re"
      R"re(\s*["']([A-Z][A-Z0-9_]*)["'](\]\s*=(?:[^=]|$))?)re");
  std::optional<std::string> named;
  std::string name;
  std::string assigned;
  while (RE2::FindAndConsume(&line, *kByName, &name, &assigned)) {
    if (IsThirdPartyVariable(name)) {
      named = "";
    } else if (assigned.empty()) {  // A map that is filled is a child's.
      return name;
    }
  }
  return named;
}

// How a line uses the environment, or empty if it does not. `line` is without
// its literals if `compiled`, and `with_literals` has them.
std::string UseOfEnvironment(std::string_view line,
                             std::string_view with_literals, bool compiled) {
  // ReadEnvironment and the three after it are bedrock's own.
  static const absl::NoDestructor<RE2> kInCode(
      R"(\b((?:__)?(?:secure_)?getenv|setenv|unsetenv|putenv|clearenv)"
      R"(|_{0,2}environ|ReadEnvironment|EnvironmentEntries)"
      R"(|EnvironmentOfThisProcess|CallersEnvironment)\b)");
  static const absl::NoDestructor<RE2> kInScripts(
      R"(\b(os\.(?:environb?|getenvb?|putenv|unsetenv)|\w+\.getenv)"
      R"(|from os import .*(?:environ|getenv|putenv|unsetenv))\b)");
  static const absl::NoDestructor<RE2> kFile(
      R"((/proc/(?:self|thread-self|\d+)/environ)\b)");
  std::string found;
  if (RE2::PartialMatch(with_literals, *kFile, &found)) return found;
  bool uses =
      RE2::PartialMatch(line, compiled ? *kInCode : *kInScripts, &found);
  if (!compiled && !uses) return "";
  return OwnVariableIn(with_literals).value_or(found);
}

}  // namespace

std::vector<Refusal> AbslStdAliases(std::string_view path,
                                    std::string_view text) {
  static const absl::NoDestructor<RE2> kAlias(
      R"(\b(absl::(?:string_view|optional|nullopt_t|nullopt|make_optional)"
      R"(|variant|monostate|bad_optional_access|bad_variant_access)"
      R"(|holds_alternative|in_place_t|in_place))\b)");
  return RefuseInCode(
      path, text,
      {.pattern = *kAlias,
       .what = "spells a std type through its absl alias",
       .fix = "write the std name (std::string_view, std::optional, "
              "std::nullopt, std::variant)",
       .rule = Rule("docs/rules/style/std-optional-string-view.md")});
}

std::vector<Refusal> AbslPrefixedStatusMacros(std::string_view path,
                                              std::string_view text) {
  static const absl::NoDestructor<RE2> kLongMacro(
      R"(\b(ABSL_(?:RETURN_IF_ERROR|ASSIGN_OR_RETURN))\()");
  return RefuseInCode(
      path, text,
      {.pattern = *kLongMacro,
       .what = "uses the long name of a status macro",
       .fix = "use the short RETURN_IF_ERROR / ASSIGN_OR_RETURN",
       .rule = Rule("docs/rules/style/propagate-with-macros.md")});
}

std::vector<Refusal> EnvironmentVariables(std::string_view path,
                                          std::string_view text) {
  bool compiled = IsCxxFile(path) || path.ends_with(".c");
  std::string code = compiled ? dcfs::CodeText(text) : std::string(text);
  std::string with_literals =
      compiled ? dcfs::WithoutComments(text) : std::string(text);
  std::vector<std::string_view> lines = TextLines(code);
  std::vector<std::string_view> literal_lines = TextLines(with_literals);
  size_t main_line = compiled ? LineOfMainWithEnvironment(code) : lines.size();
  std::vector<Refusal> refusals;
  for (size_t i = 0; i < lines.size(); ++i) {
    if (!compiled && BeginsAComment(lines[i])) continue;
    std::string use =
        i == main_line ? "main's third parameter"
                       : UseOfEnvironment(lines[i], literal_lines[i], compiled);
    if (use.empty()) continue;
    refusals.emplace_back(
        Phrase::About(At(path, i), "uses the environment (", use, ")"),
        Phrase("take the value as an argument or a flag of the program; if "
               "third-party code needs the variable, a row in the list of "
               "exceptions names that code"),
        Rule("docs/rules/style/no-environment-variables.md"));
  }
  return refusals;
}

std::vector<Refusal> ErrnoOutsideWrappers(std::string_view path,
                                          std::string_view text) {
  static const absl::NoDestructor<RE2> kWrappers(
      R"((?:backing_)?syscalls\w*\.(?:cc|h))");
  // Not the headers errno.h and errno-base.h.
  static const absl::NoDestructor<RE2> kErrno(R"(\b(errno)(?:$|[^\w.-]))");
  std::string_view name = BaseName(path);
  if (RE2::FullMatch(name, *kWrappers) && !name.ends_with("_test.cc")) {
    return {};
  }
  return RefuseInCode(
      path, text,
      {.pattern = *kErrno,
       .what = "uses errno outside the wrappers of the system calls",
       .fix = "call a wrapper of bedrock/syscalls.h, or add one, and return "
              "the status that it gives",
       .rule = Rule("docs/rules/style/status-only-error-channel.md")});
}

std::vector<Refusal> DebugLogging(std::string_view path,
                                  std::string_view text) {
  static const absl::NoDestructor<RE2> kDebugMacro(
      R"(\b(DLOG(?:_IF|_EVERY_N|_FIRST_N|_EVERY_N_SEC|_EVERY_POW_2)?)"
      R"(|DVLOG|DPLOG|DCHECK(?:_[A-Z]+)?|DQCHECK)"
      R"(|ABSL_DLOG|ABSL_DCHECK(?:_[A-Z]+)?)\s*\()");
  return RefuseInCode(
      path, text,
      {.pattern = *kDebugMacro,
       .what = "uses a debug-only logging or check macro, which the shipped "
               "binary does not run",
       .fix = "use LOG, VLOG (rate-limited with LOG_EVERY_N where it can fire "
              "per request), CHECK or, in a function that returns a Status, "
              "RET_CHECK",
       .rule = Rule("docs/rules/style/abseil-logging.md")});
}

std::vector<Refusal> FixedArrays(std::string_view path, std::string_view text) {
  std::vector<Refusal> refusals;
  std::string code = dcfs::WithoutComments(text);
  std::vector<std::string_view> lines = TextLines(code);
  for (size_t i = 0; i < lines.size(); ++i) {
    if (!IsBufferSizedOnce(lines[i])) continue;
    refusals.emplace_back(
        Phrase::About(At(path, i),
                      "makes a local std::vector or std::string "
                      "with a size, which it keeps"),
        Phrase("make it an absl::FixedArray; one that does grow later goes in "
               "the list of exceptions"),
        Rule("docs/rules/style/fixed-arrays.md"));
  }
  return refusals;
}

std::vector<Refusal> NodiscardOnStatus(std::string_view path,
                                       std::string_view text) {
  static const absl::NoDestructor<RE2> kNodiscard(
      R"((\[\[nodiscard\]\]|ABSL_MUST_USE_RESULT)\s+absl::Status(?:Or<|\s))");
  return RefuseInCode(
      path, text,
      {.pattern = *kNodiscard,
       .what = "marks a function that returns absl::Status or StatusOr, which "
               "are must-use already",
       .fix = "remove the attribute",
       .rule = Rule("docs/rules/style/nodiscard.md")});
}

std::vector<Refusal> NodeHashWithoutReason(std::string_view path,
                                           std::string_view text) {
  static const absl::NoDestructor<RE2> kNodeHash(
      R"(\bnode_hash_(?:map|set)\s*<)");
  static const absl::NoDestructor<RE2> kKey(R"((?i)\bkeys?\b)");
  return RefuseWithoutReason(
      path, text,
      {.pattern = *kNodeHash,
       .reason = *kKey,
       .what = "uses node_hash_map or node_hash_set with no comment "
               "that says why the keys must keep their address too",
       .fix = "use absl::flat_hash_map<Key, std::unique_ptr<Value>> if only "
              "the values must keep theirs, or say in a comment above why "
              "the keys must stay put as well",
       .rule = Rule("docs/rules/style/hash-table-choice.md")});
}

std::vector<Refusal> SharedOwnershipWithoutReason(std::string_view path,
                                                  std::string_view text) {
  static const absl::NoDestructor<RE2> kShared(
      R"(\bstd::(?:shared_ptr|(?:make|allocate)_shared(?:_for_overwrite)?)"
      R"(|enable_shared_from_this)\b)");
  static const absl::NoDestructor<RE2> kOwners(
      R"((?i)\b(?:share[sd]?|sharing|own|owns|owned|owners?|ownership)\b)");
  return RefuseWithoutReason(
      path, text,
      {.pattern = *kShared,
       .reason = *kOwners,
       .what = "shares ownership with no comment that says why",
       .fix = "give the object one owner, such as a member or a "
              "std::unique_ptr, and pass a reference to whoever only uses it, "
              "also if it never changes; if no owner can outlive every use, "
              "say so in a comment above, best on one alias of the type",
       .rule = Rule("docs/rules/style/shared-ownership.md")});
}

std::vector<Refusal> UnseededRandom(std::string_view path,
                                    std::string_view text) {
  static const absl::NoDestructor<RE2> kUnseeded(
      R"((\babsl::(?:Insecure)?BitGen(?:\s+\w+\s*(?:\{\s*\}|;))"
      R"(|\s*(?:\(\s*\)|\{\s*\}))|\bstd::random_device\b)"
      R"(|\bgetrandom\s*\())");
  std::vector<Refusal> refusals = RandomSourcesRead(path, text);
  if (!IsCxxFile(path) && !path.ends_with(".c")) return refusals;
  absl::c_move(
      RefuseInCode(path, text,
                   {.pattern = *kUnseeded,
                    .what = "takes a random number that nobody can say "
                            "beforehand",
                    .fix = "give the generator a std::seed_seq",
                    .rule = kUnseededRule}),
      std::back_inserter(refusals));
  return refusals;
}

std::vector<Refusal> UnsafeBufferPragma(std::string_view path,
                                        std::string_view text) {
  static const absl::NoDestructor<RE2> kPragma(
      R"(^\s*(#\s*pragma\s+clang\s+unsafe_buffer_usage)\b)");
  return RefuseInCode(
      path, text,
      {.pattern = *kPragma,
       .what = "silences -Wunsafe-buffer-usage",
       .fix = "make the span with bedrock::SpanOf(pointer, count) of "
              "@bedrock//bedrock:span_of, only for a pointer and a count "
              "somebody else hands us; a buffer of ours has a container to "
              "make its span from",
       .rule = Rule("docs/rules/style/span-of-factory.md")});
}

}  // namespace groundrules
