// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/redundant_tests/new_tests.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/no_destructor.h"
#include "absl/base/nullability.h"
#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/container/fixed_array.h"
#include "absl/functional/function_ref.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_join.h"
#include "absl/strings/str_replace.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/status.h"
#include "bedrock/whole_file.h"
#include "checks/starlark.h"
#include "checks/test_cases.h"
#include "re2/re2.h"
#include "tools/coverage/diff_coverage.h"
#include "tools/redundant_tests/case_outcomes.h"
#include "tools/redundant_tests/catches_lines.h"
#include "tools/redundant_tests/switched_mistakes.h"
#include "weakens/command_runner.h"

namespace bedrock {
namespace {

using Names = absl::btree_set<std::string>;

// chosen: a run of a small test takes a second on BuildBuddy, and 64 at once.
constexpr size_t kMostMistakes = 400;
// chosen: of the unit tests that have a case's file, how many are tried if no
// planted mistake is seen by it in the ones before. A library of cases may be
// linked into dozens.
constexpr size_t kMostPrograms = 4;
// chosen: before a case is refused, the mistakes that did not fit in one build
// are tried too, in up to three more.
constexpr size_t kMostParts = 4;
// chosen: of the mistakes that a new case catches, how many the other tests try
// at once. Most cases differ in one of the first few.
constexpr size_t kTriedAtOnce = 24;
// chosen: fewer with a proof, which takes seconds each time.
constexpr size_t kTriedAtOnceByProofs = 8;
// The numbers of all have to fit on the command line of a guest's kernel.
constexpr size_t kMostNumbers = 200;
// chosen: of such a command line, which x86 ends after 2048 bytes, what names
// the cases to run.
constexpr size_t kMostFilter = 600;
// chosen: with fewer, a new case may well catch none. No more are planted if a
// test takes long each time.
constexpr size_t kFewMistakes = 64;
// The limits are guards against a hang. Of a planted run that the guard of the
// clock stopped, the case that it was in has neither caught the mistake nor
// missed it, so that load makes no catch; one that worked too long for its own
// limit is a catch. A run may take kRoom times what the slowest of its tests
// took without a mistake, on the same machines minutes before, and some minutes
// besides. A time that was measured only sizes a guard.
//
// chosen: of the first run, which measures, the limit of Bazel's longest class.
// It has each test in one piece, so that one with shards takes as long as all
// of them.
constexpr int kHangSeconds = 3600;
// chosen: as above. A mistake that hangs a test costs the whole guard, which
// with ten times would be an hour for one that takes 6 minutes. Load makes a
// quick test slower by more than that, and has the seconds below for it.
// A test that takes long and hangs by working may meet this guard before the
// limit of its work, and then shows nothing.
constexpr int kRoom = 4;
// chosen: of the time that a program works, which ten busy threads have in one
// second of the clock. The limit of the clock ends the others.
constexpr int kCpuRoom = 10;
// chosen: as above.
constexpr int kMoreCpuSeconds = 60;
// chosen: of the time of a run, which also has a guest to start.
constexpr int kMoreRunSeconds = 120;
// chosen: nothing says what a proof takes without a mistake. Most take seconds,
// and one that is stopped with a mistake counts as not finding it: a guard of
// the clock that still decides (a follow-up: a limit of its CPU time).
constexpr int kProofSeconds = 600;
// Of the tests `$all` of a query, those with more than one shard, and those
// that are declared small.
constexpr std::string_view kHaveShards =
    "attr(shard_count, '^([2-9]|[1-9][0-9]+)$', $all)";
constexpr std::string_view kAreSmall = "attr(size, '^small$', $all)";
// chosen: the labels of one query, as Linux takes 128 KiB in one argument.
constexpr size_t kMostLabels = 500;
// chosen: the tests that a new one is compared with, and those in guests, which
// take 3 to 60 seconds.
constexpr size_t kMostTests = 10;
// chosen: as above.
constexpr size_t kMostGuestTests = 4;
// chosen: the proofs that a new test is compared with. dircachefs has more than
// a thousand, and one takes seconds with each mistake.
constexpr size_t kMostProofs = 12;
// Steps in the graph of the build from a file to the proof of its library, by
// proved_test.bzl or in dircachefs, and beyond what a library between adds.
constexpr int kNearestProof = 4;
// chosen: two libraries between.
constexpr int kFurthestProof = 8;
// chosen: more than one leaves out the lines that the first errors hid.
constexpr int kMostBuilds = 8;
// chosen: most that does not compile is gone after two. Each build after these
// leaves out the mistakes around an error, twice as far as the one before.
constexpr int kExactBuilds = 3;

bool IsTestFile(std::string_view path) {
  return absl::EndsWith(path, "_test.cc");
}

// Whether `path` is code that a test may test, by its name alone.
bool IsCodeFile(std::string_view path) {
  return (absl::EndsWith(path, ".cc") || absl::EndsWith(path, ".h")) &&
         !IsTestFile(path);
}

// Whether `path` is code for tests, such as a fixture, by its name alone.
bool IsTestonly(std::string_view path) {
  return absl::StrContains(path, "testonly") ||
         absl::StrContains(path, "test_helper");
}

// Takes the code for tests out of `files` and returns it.
Names TakeTestonly(Names &files) {
  Names testonly;
  absl::erase_if(files, [&](const std::string &label) {
    if (!IsTestonly(label)) return false;
    testonly.insert(label);
    return true;
  });
  return testonly;
}

// The files of `files` that have the name of the test `target`.
Names NamesakesOf(const Names &files, std::string_view target) {
  Names namesakes;
  for (const std::string &label : files) {
    std::string_view stem = label;
    stem = stem.substr(stem.rfind(':'));
    stem = stem.substr(0, stem.rfind('.'));
    if (absl::EndsWith(target, absl::StrCat(stem, "_test"))) {
      namesakes.insert(label);
    }
  }
  return namesakes;
}

// Whether a commit may name a mistake in `path`. In a test, it would show what
// that test expects and nothing else.
bool MayBeNamed(std::string_view path) {
  if (IsCodeFile(path) || absl::EndsWith(path, ".patch")) return true;
  // C and assembly may be for another machine, whose code a test runs in an
  // emulator. None is planted there.
  static constexpr std::string_view kKinds[] = {".bzl", ".c", ".S"};
  return absl::c_any_of(kKinds, [&](std::string_view kind) {
    return absl::EndsWith(path, kind) &&
           !absl::EndsWith(path, absl::StrCat("_test", kind));
  });
}

// dir/file.cc of //dir:file.cc.
std::string PathOf(std::string_view label) {
  std::string path(absl::StripPrefix(label, "//"));
  absl::c_replace(path, ':', '/');
  return std::string(absl::StripPrefix(path, "/"));
}

// //dir:file.cc or a target, as Bazel's query finds a file by its path.
std::string SetOf(const Names &names) {
  return absl::StrCat("set(", absl::StrJoin(names, " "), ")");
}

// The programs among `expression` that are a unit test: a cc_test, and what a
// qemu_cc_test runs in its virtual machine, which is NAME_bin.
std::string ProgramsIn(std::string_view expression) {
  return absl::StrCat("let all = ", expression,
                      " in kind(cc_test, $all) + filter('_bin$', "
                      "attr(testonly, 1, kind(cc_binary, $all)))");
}

bool RunsInAGuest(std::string_view program) {
  return absl::EndsWith(program, "_bin");
}

// The test that runs `program`.
std::string TestOf(std::string_view program) {
  return std::string(absl::StripSuffix(program, "_bin"));
}

Names Lines(std::string_view output) {
  return absl::StrSplit(output, '\n', absl::SkipWhitespace());
}

// Whether `path` is below a directory of `bazelignore`, the text of such a file:
// Bazel reads none of those, so what is there is no target of this module.
bool IsIgnored(std::string_view path, std::string_view bazelignore) {
  return absl::c_any_of(Lines(bazelignore), [&](std::string_view line) {
    line = absl::StripSuffix(absl::StripAsciiWhitespace(line), "/");
    return !absl::StartsWith(line, "#") &&
           absl::StartsWith(path, absl::StrCat(line, "/"));
  });
}

// The names of the cases in `code`.
Names CasesOf(std::string_view code) {
  Names names;
  for (const groundrules::TestCase &test : groundrules::ReadTestCases(code)) {
    names.insert(absl::StrCat(test.suite, ".", test.name));
  }
  return names;
}

// For each suite with a TEST_P in `code`, how many of them `were` there.
absl::btree_map<std::string, int> OldTestsOf(std::string_view code,
                                             const Names &were) {
  absl::btree_map<std::string, int> tests;
  for (const groundrules::TestCase &test : groundrules::ReadTestCases(code)) {
    // gtest runs no DISABLED_ one.
    if (!test.fixture.starts_with("TEST_P ") ||
        absl::StartsWith(test.name, "DISABLED_")) {
      continue;
    }
    tests[test.suite] +=
        were.contains(absl::StrCat(test.suite, ".", test.name)) ? 1 : 0;
  }
  return tests;
}

// Adds to `were` the cases of `code`, and to `rows` those of each of its
// instantiations, by PREFIX/SUITE.
void ReadBefore(std::string_view code, Names &were,
                absl::btree_map<std::string, std::optional<int>> &rows) {
  Names cases = CasesOf(code);
  were.insert(cases.begin(), cases.end());
  for (const groundrules::Instantiation &each :
       groundrules::ReadInstantiations(code)) {
    rows[absl::StrCat(each.prefix, "/", each.suite)] = each.rows;
  }
}

// Why the new rows of a suite with `tests` TEST_P that were there are not
// judged, which has `has` rows and had those that `rows` has by `name`;
// nothing if it has no more.
std::optional<std::string> WhyNotJudged(
    std::optional<int> has,
    const absl::btree_map<std::string, std::optional<int>> &rows,
    const std::string &name, int tests) {
  auto was = rows.find(name);
  std::optional<int> had = was == rows.end() ? 0 : was->second;
  if (!has.has_value() || !had.has_value()) {
    return "a new row of it cannot be counted";
  }
  if (*has <= *had) return std::nullopt;
  return absl::StrCat("they are new rows of a suite (cases: ",
                      (*has - *had) * tests, ")");
}

// A token of literals that follow each other, as one literal: where a formatter
// breaks the line between them, or breaks one in two, says nothing of a body.
std::string Joined(std::string_view token) {
  static const absl::NoDestructor<RE2> kLiterals(
      R"re((?:"(?:[^"\\\n]|\\.)*"\s*)+)re");
  if (!RE2::FullMatch(token, *kLiterals)) return std::string(token);
  static const absl::NoDestructor<RE2> kLiteral(R"re("((?:[^"\\\n]|\\.)*)")re");
  std::string joined = "\"";
  std::string_view part;
  while (RE2::FindAndConsume(&token, *kLiteral, &part)) joined += part;
  joined += '"';
  return joined;
}

// Each case of `code` with all that must be equal for it to be the same case
// elsewhere: its name, what sets it up and the words of its body.
std::vector<std::vector<std::string>> BodiesOf(std::string_view code) {
  std::vector<std::vector<std::string>> bodies;
  for (const groundrules::TestCase &test : groundrules::ReadTestCases(code)) {
    std::vector<std::string> &body = bodies.emplace_back();
    body.push_back(absl::StrCat(test.suite, ".", test.name));
    body.push_back(test.fixture);
    for (const std::string &token : test.tokens) body.push_back(Joined(token));
  }
  return bodies;
}

using Bodies = absl::btree_map<std::string, std::vector<std::string>>;

// The bodies of `code` by the name of the case.
Bodies BodiesByName(std::string_view code) {
  Bodies bodies;
  for (std::vector<std::string> &body : BodiesOf(code)) {
    std::string name = body.front();
    bodies.emplace(std::move(name), std::move(body));
  }
  return bodies;
}

// A module that MODULE.bazel pins with git_override.
struct Pin {
  std::string module;
  std::string commit;
  std::string remote;
};

absl::StatusOr<std::vector<Pin>> PinsOf(std::string_view module_file) {
  ASSIGN_OR_RETURN(groundrules::StarlarkNode root,
                   groundrules::ParseStarlark(module_file));
  std::vector<Pin> pins;
  for (const groundrules::StarlarkNode *call :
       groundrules::CallsOf(root, "git_override")) {
    auto argument = [call](std::string_view name) {
      const groundrules::StarlarkNode *value =
          groundrules::KeywordArgument(*call, name);
      return value == nullptr ? std::string() : value->text;
    };
    Pin pin = {.module = argument("module_name"),
               .commit = argument("commit"),
               .remote = argument("remote")};
    // One that names a tag or a branch says nothing of what the base had.
    if (!pin.commit.empty() && !pin.remote.empty()) {
      pins.push_back(std::move(pin));
    }
  }
  return pins;
}

// One case, and the unit test it is in.
struct NewCase {
  std::string test;
  std::string file;
  // As BodiesOf has it.
  std::vector<std::string> body;
};

// A file of the checkout, and the mistakes to plant in it.
struct Planted {
  std::string text;
  std::vector<SwitchedMistake> mistakes;
};
// By the path.
using PlantedFiles = absl::btree_map<std::string, Planted>;

// What the runs of some unit tests said.
struct Runs {
  // By the number of the run, from 1.
  absl::btree_map<int, CaseResults> results;
  // The tests that a run has no log of, or the proofs that did not end in it,
  // with its number.
  absl::btree_set<std::pair<std::string, int>> lost;
  // The runs of tests that did not come to their end, with their numbers.
  absl::btree_set<std::pair<std::string, int>> stopped;
  // Those of them that a guard of the clock stopped, and the case that each was
  // in.
  absl::btree_map<std::pair<std::string, int>, std::string> hung;
  // By the test, its cases that ran.
  absl::btree_map<std::string, Names> cases_of;
  // What Bazel says of the failure, of those lost runs that it names.
  absl::btree_map<std::pair<std::string, int>, std::string> failures;
  // The same, by the test, of one that crashed with no mistake on.
  absl::btree_map<std::string, std::string> crashed;
};

// What some unit tests did with planted mistakes.
struct Outcomes {
  CaseRecords records;
  // The cases that did not run with a mistake, as their program ended in one
  // before them, by the case and the number of the mistake, and the tests in
  // which that was.
  absl::btree_map<std::pair<std::string, int>, Names> cut_off;
};

// One command that runs tests.
struct Batch {
  Names users;
  // Of each run but the last. 0 is of a mistake that is left out.
  std::vector<int> mistakes;
  // The cases to run, as gtest takes them. Empty: all.
  std::string filter = {};
};

// The filter of gtest for the case `test`, also as an instance of it or of its
// suite: AddCaseResults gives them one name.
std::string FilterOf(std::string_view test) {
  std::pair<std::string_view, std::string_view> name =
      absl::StrSplit(test, '.');
  return absl::StrReplaceAll(
      "SUITE.CASE:SUITE.CASE/*:*/SUITE.CASE:*/SUITE.CASE/*:SUITE/*.CASE:"
      "*/SUITE/*.CASE",
      {{"SUITE", name.first}, {"CASE", name.second}});
}

// The same for each of `tests`.
std::string FilterOfAll(const Names &tests) {
  return absl::StrJoin(
      tests, ":", [](std::string *absl_nonnull out, std::string_view test) {
        absl::StrAppend(out, FilterOf(test));
      });
}

// What `bazel test` ends with: all pass, one does not build, one fails, there
// is none (src/main/protobuf/failure_details.proto of Bazel).
constexpr int kTestsFailed = 3;
// src/main/protobuf/failure_details.proto of Bazel, as above.
constexpr std::array kEndsOfTests = {0, 1, kTestsFailed, 4};

// What Bazel says of each test in its short summary, such as PASSED or
// NO STATUS, by its label.
absl::btree_map<std::string, std::string> StatusesIn(std::string_view output) {
  static const absl::NoDestructor<RE2> kStatus(
      R"((?m)^(//\S+) +(?:\([^)\n]*\) )?([A-Z]+(?: [A-Z]+)*))");
  absl::btree_map<std::string, std::string> statuses;
  std::string test;
  std::string status;
  while (RE2::FindAndConsume(&output, *kStatus, &test, &status)) {
    statuses[test] = status;
  }
  return statuses;
}

// Whether a status says how the test is, and not what stood in its way.
bool IsResult(std::string_view status) {
  return status == "PASSED" || status == "FAILED" || status == "SKIPPED";
}

// Whether a guest's own guard stopped it (test/qemu/run_qemu_main.cc and
// uml_runner.cc). Bazel says FAILED of that.
bool SaysHang(std::string_view log) {
  static const absl::NoDestructor<RE2> kHang(
      R"((?m)^== RESULT: .*HANG-SUSPECTED)");
  return RE2::PartialMatch(log, *kHang);
}

// Nobody can say what a test would have, so there is no verdict.
absl::Status NoResult(const std::vector<std::string> &tests) {
  return FailedPreconditionErrorBuilder()
         << "could not say, as these tests gave no result: "
         << absl::StrJoin(tests, ", ")
         << "; run it again, and if one is stopped again, find what stops it";
}

// A new case that still may repeat another check.
struct Pending {
  Unproven found = {};
  // No planted mistake says what it catches: one that a commit names may.
  bool unseen = false;
  // The cases beside it in its file that have caught all that it has so far,
  // those of other tests, and the proofs. No value: all, as none has run.
  std::optional<Names> own = std::nullopt;
  std::optional<Names> others = std::nullopt;
  std::optional<Names> proofs = std::nullopt;
  // The mistakes that it catches of those that are planted.
  absl::btree_set<int> caught = {};
  // It came to its end and passed in every run of those that count against a
  // line that pins it to the kernel, in its test.
  bool passed_all = true;
};

// Whether no other check may make its claims. Of one that catches nothing, any
// other is as good, if there is one. Proofs that did not run say nothing of it.
bool IsAlone(const Pending &pending, bool has_others) {
  if (pending.unseen || !pending.found.untrue.empty()) return false;
  bool has_other = !pending.others && has_others;
  for (const auto &names : {pending.own, pending.others, pending.proofs}) {
    has_other |= names && !names->empty();
  }
  return !has_other;
}

// Whether planted mistakes see the case and no line of it was found untrue.
bool IsOpen(const Pending &pending) {
  return !pending.unseen && pending.found.untrue.empty();
}

// Whether another test may still say what this one cannot see.
bool MayBeSeenByAnother(const Pending &pending) {
  return pending.unseen && pending.found.untrue.empty();
}

// What is said of one that is not alone.
Unproven VerdictOf(Pending pending) {
  // Two unit tests may have a case of one name.
  Names same;
  for (const auto &names : {pending.own, pending.others, pending.proofs}) {
    if (names) same.insert(names->begin(), names->end());
  }
  pending.found.others.assign(same.begin(), same.end());
  pending.found.unseen = pending.unseen;
  return std::move(pending.found);
}

// Leaves in `names` only what is in `same`.
void Narrow(std::optional<Names> &names, const Names &same) {
  if (!names) {
    names = same;
    return;
  }
  absl::erase_if(*names,
                 [&](const std::string &name) { return !same.contains(name); });
}

// A test and its log, in what Bazel prints of it.
const RE2 &TestLogPattern() {
  static const absl::NoDestructor<RE2> kLog(
      R"((?ms)^=+ Test output for (//[^\n]*):$(.*?)^={80}$)");
  return *kLog;
}

constexpr std::string_view kPlanted = "_planted";
// The checks of the sources read a planted mistake as the author's own: a 0
// that becomes a 1 is a timeout without a comment. They run as validations.
constexpr std::string_view kNoChecks = "--norun_validations";

// The case that a planted_proof_test (bedrock/proof/verdict_test.bzl) writes
// of itself.
std::string CaseOfProof(std::string_view target) {
  target.remove_prefix(target.find(':') + 1);
  return absl::StrCat("Proof.", absl::StripSuffix(target, kPlanted));
}

// What each MistakeKind does, in the order of the enum.
constexpr std::array<std::string_view, 13> kDoes = {
    "a condition is false",
    "a condition is true",
    "what is returned is the opposite",
    "a statement does not run",
    "a number is one more",
    "a boundary is off by one",
    "a default is returned",
    "a string is empty",
    "a character is another",
    "an alternative of a pattern is gone",
    "a flag is gone",
    "a loop stops after one turn",
    "a loop leaves out its first turn",
};
static_assert(kDoes.size() ==
              static_cast<size_t>(MistakeKind::kNotFirst) + 1);

// What a run is of. A proof may not end with a mistake.
enum class Kind { kTests, kProofs };

class Range {
 public:
  Range(groundrules::CommandRunner &runner, const NewTestsOptions &options,
        absl::FunctionRef<void(std::string_view)> say,
        std::vector<std::string> *absl_nonnull unjudged)
      : runner_(&runner), options_(&options), say_(say), unjudged_(unjudged) {}

  absl::StatusOr<std::vector<Unproven>> Judge() {
    ASSIGN_OR_RETURN(std::string status, Ask({"git", "status", "--porcelain"}));
    if (!status.empty()) {
      return FailedPreconditionErrorBuilder()
             << options_->tree << " is not a clean checkout: " << status;
    }
    // The base may have commits that the range does not follow.
    ASSIGN_OR_RETURN(base_, Ask({"git", "merge-base", options_->base, "HEAD"}));
    absl::StripTrailingAsciiWhitespace(&base_);
    ASSIGN_OR_RETURN(std::string changed, Ask({"git", "diff", "--name-only",
                                               "--no-renames", base_, "HEAD"}));
    changed_ = Lines(changed);
    ASSIGN_OR_RETURN(
        std::string messages,
        Ask({"git", "log", "--format=%B", absl::StrCat(base_, "..HEAD")}));
    ASSIGN_OR_RETURN(named_, ParseCatchesLines(messages));
    std::vector<KernelFact> facts = ParseKernelFacts(messages);
    for (const KernelFact &fact : facts) pinned_.insert(fact.test);
    for (const NamedMistake &mistake : named_) {
      if (!MayBeNamed(mistake.file)) {
        return InvalidArgumentErrorBuilder()
               << "a Catches line names a mistake in " << mistake.file
               << ", which is not code that a test tests";
      }
    }
    ASSIGN_OR_RETURN(std::vector<NewCase> cases, NewCases());
    RETURN_IF_ERROR(DropMoved(cases));
    absl::btree_map<std::string, std::vector<std::string>> by_file;
    Names added = ignored_cases_;
    for (NewCase &each : cases) {
      added.insert(each.test);
      by_file[each.file].push_back(std::move(each.test));
    }
    std::vector<Unproven> unproven;
    if (by_file.empty()) {
      AddUntried(added, unproven);
      return WithKernelFacts(facts, std::move(unproven));
    }
    ASSIGN_OR_RETURN(std::string diff, Ask({"git", "diff", "--unified=0",
                                            "--no-renames", base_, "HEAD"}));
    ASSIGN_OR_RETURN(added_, ParseChangedLines(diff));
    ASSIGN_OR_RETURN(std::string log,
                     Ask({"git", "log", "--format=%x00", "--name-only",
                          "--no-renames", absl::StrCat(base_, "..HEAD")}));
    for (std::string_view files : absl::StrSplit(log, '\0')) {
      commits_.push_back(Lines(files));
    }
    ASSIGN_OR_RETURN(tests_, Query("tests(//...)"));
    for (const auto &[file, tests] : by_file) {
      RETURN_IF_ERROR(JudgeFile(file, tests, unproven));
    }
    AddUntried(added, unproven);
    return WithKernelFacts(facts, std::move(unproven));
  }

 private:
  // Lets a case pass that a line of `facts` names, if it caught none of the
  // planted mistakes that count against the line. Says each line, as only a
  // reviewer can judge it.
  std::vector<Unproven> WithKernelFacts(const std::vector<KernelFact> &facts,
                                        std::vector<Unproven> unproven) {
    for (const KernelFact &fact : facts) {
      say_(absl::StrCat("a reviewer must judge this Catches line: ", fact.test,
                        " pins the kernel's ", fact.function,
                        AlsoPinnedBy(facts, fact)));
      // One that fails as it is has caught none either, and does not pass.
      std::erase_if(unproven, [&](const Unproven &each) {
        return each.test == fact.test && !each.unseen && !each.caught_own &&
               each.untrue.empty() && each.untried.empty();
      });
    }
    return unproven;
  }

  // ", also pinned by" the other cases whose line names the kernel function
  // of `fact`, in whatever version: the reviewer must compare them.
  static std::string AlsoPinnedBy(const std::vector<KernelFact> &facts,
                                  const KernelFact &fact) {
    auto named = [](const KernelFact &one) {
      return std::string_view(one.function)
          .substr(0, one.function.find('`', 1));
    };
    Names others;
    for (const KernelFact &other : facts) {
      if (other.test != fact.test && named(other) == named(fact)) {
        others.insert(other.test);
      }
    }
    if (others.empty()) return "";
    return absl::StrCat(", also pinned by ", absl::StrJoin(others, " "));
  }

  // What a program prints, which must end well, or with `also_well`.
  absl::StatusOr<std::string> Ask(const std::vector<std::string> &command,
                                  int also_well = 0) {
    ASSIGN_OR_RETURN(groundrules::CommandResult result, runner_->Run(command));
    if (result.exit_code != 0 && result.exit_code != also_well) {
      return InternalErrorBuilder()
             << absl::StrJoin(command, " ") << " ended with "
             << result.exit_code << ": " << result.output;
    }
    return std::move(result.output);
  }

  std::vector<std::string> Bazel(std::vector<std::string> words) const {
    std::vector<std::string> command = options_->bazel;
    command.insert(command.end(), std::make_move_iterator(words.begin()),
                   std::make_move_iterator(words.end()));
    return command;
  }

  absl::StatusOr<Names> Query(const std::string &query) {
    ASSIGN_OR_RETURN(
        std::string output,
        Ask(Bazel({"query", "--noshow_progress", "--ui_event_filters=-info",
                   "--output=label", query})));
    return Labels(output);
  }

  // Of a query that follows what the targets depend on. That loads also what no
  // build needs, such as a benchmark's library, which may be out of reach. Then
  // Bazel answers with the rest. What is left out can be only a target that
  // cannot be built, as "tests(//...)" has loaded all that is the project's
  // own. `options` are more words of the command, before the query.
  absl::StatusOr<Names> QueryFar(const std::string &query,
                                 const std::vector<std::string> &options = {}) {
    std::vector<std::string> words = {"query", "--noshow_progress",
                                      "--ui_event_filters=-info",
                                      "--keep_going", "--output=label"};
    words.insert(words.end(), options.begin(), options.end());
    words.push_back(query);
    // What Bazel ends with when it has answered in part.
    constexpr int kInPart = 3;
    ASSIGN_OR_RETURN(std::string output, Ask(Bazel(std::move(words)), kInPart));
    static const absl::NoDestructor<RE2> kError(R"((?m)^(ERROR: .*))");
    std::string error;
    if (!is_part_said_ && RE2::PartialMatch(output, *kError, &error)) {
      is_part_said_ = true;
      say_(absl::StrCat("not all that the project names can be loaded: ",
                        error));
    }
    return Labels(output);
  }

  static Names Labels(std::string_view output) {
    Names labels = Lines(output);
    // What Bazel says besides, such as a warning.
    absl::erase_if(labels, [](std::string_view line) {
      return !absl::StartsWith(line, "//");
    });
    return labels;
  }

  std::string InTree(std::string_view path) const {
    return absl::StrCat(options_->tree, "/", path);
  }

  // What is not judged for what the tree says: it is said, and said again at
  // the end. What a run does instead of a verdict refuses.
  void NotJudged(std::string why) {
    say_(why);
    unjudged_->push_back(std::move(why));
  }

  // A changed test file.
  struct TestFile {
    // Its text at the base and at the head, empty if it is not there.
    std::string before;
    std::string after;
    Names old;
    Names now;
    Bodies bodies;
    bool is_ignored = false;
  };

  // Says of the rows that a TEST_P which was there got, that their cases are
  // not judged: gtest names them by their places and not by what they hold.
  // `files` are the changed test files.
  void SayNewRows(const absl::btree_map<std::string, TestFile> &files) {
    Names were;
    // By PREFIX/SUITE, those of the base.
    absl::btree_map<std::string, std::optional<int>> old_rows;
    for (const auto &[path, file] : files) {
      ReadBefore(file.before, were, old_rows);
    }
    for (const auto &[path, file] : files) {
      absl::btree_map<std::string, int> old_tests =
          OldTestsOf(file.after, were);
      for (const groundrules::Instantiation &each :
           groundrules::ReadInstantiations(file.after)) {
        // One whose TEST_P is in no changed file has at least one.
        auto found = old_tests.find(each.suite);
        int tests = found == old_tests.end() ? 1 : found->second;
        if (tests == 0) continue;
        std::string name = absl::StrCat(each.prefix, "/", each.suite);
        std::optional<std::string> why =
            WhyNotJudged(each.rows, old_rows, name, tests);
        if (why) {
          NotJudged(
              absl::StrCat("not judged, as ", *why, ": ", name, " in ", path));
        }
      }
    }
  }

  void NoteCaseLines(const std::string &path, std::string_view code) {
    for (const groundrules::TestCase &each : groundrules::ReadTestCases(code)) {
      case_lines_[{path, absl::StrCat(each.suite, ".", each.name)}] = each.line;
    }
  }

  absl::StatusOr<TestFile> ReadTestFile(const std::string &path) {
    TestFile file;
    std::vector<std::string> show = {"git", "show",
                                     absl::StrCat(base_, ":", path)};
    ASSIGN_OR_RETURN(groundrules::CommandResult before, runner_->Run(show));
    // A file that is new has no text there.
    if (before.exit_code == 0) {
      file.old = CasesOf(before.output);
      file.before = std::move(before.output);
    }
    absl::StatusOr<std::string> after = ReadFileToString(InTree(path));
    // Nor has one that is gone here.
    if (absl::IsNotFound(after.status())) return file;
    RETURN_IF_ERROR(after.status());
    file.now = CasesOf(*after);
    file.bodies = BodiesByName(*after);
    NoteCaseLines(path, *after);
    file.after = *std::move(after);
    return file;
  }

  // The changed test files, by their paths.
  absl::StatusOr<absl::btree_map<std::string, TestFile>> ReadTestFiles() {
    absl::StatusOr<std::string> ignored =
        ReadFileToString(InTree(".bazelignore"));
    // A project need not have one.
    if (absl::IsNotFound(ignored.status())) ignored = std::string();
    RETURN_IF_ERROR(ignored.status());
    absl::btree_map<std::string, TestFile> files;
    for (const std::string &path : changed_) {
      if (!IsTestFile(path)) continue;
      ASSIGN_OR_RETURN(TestFile file, ReadTestFile(path));
      file.is_ignored = IsIgnored(path, *ignored);
      files[path] = std::move(file);
    }
    return files;
  }

  // The cases that the head has and the base has not, by their names: one that
  // moved to another file is not new, and moved only if it is gone from where
  // it was. Not those of a file that has lost as many or more, which may be
  // their old names, or cases that were merged.
  absl::StatusOr<std::vector<NewCase>> NewCases() {
    ASSIGN_OR_RETURN(auto files, ReadTestFiles());
    Names gone;
    Names now;
    for (const auto &[path, file] : files) {
      now.insert(file.now.begin(), file.now.end());
      // A case that comes from another module was never judged here.
      if (file.is_ignored) continue;
      absl::c_set_difference(file.old, file.now,
                             std::inserter(gone, gone.end()));
    }
    SayNewRows(files);
    std::vector<NewCase> cases;
    for (auto &[path, file] : files) {
      absl::erase_if(file.now, [&](const std::string &test) {
        // gtest runs neither such a case nor one of such a suite.
        return file.old.contains(test) || gone.contains(test) ||
               absl::StartsWith(test, "DISABLED_") ||
               absl::StrContains(test, ".DISABLED_");
      });
      absl::erase_if(file.old, [&](const std::string &test) {
        return now.contains(test);
      });
      if (file.now.empty()) continue;
      if (file.is_ignored) {
        NotJudged(absl::StrCat("not judged, as .bazelignore has its directory: ",
                               path));
        ignored_cases_.merge(file.now);
        continue;
      }
      if (file.old.size() >= file.now.size()) {
        NotJudged(absl::StrCat("not judged, as ", file.old.size(),
                               " other cases are gone: ", path));
        // What a line says of one of them does not hang on what is gone.
        absl::erase_if(file.now, [&](const std::string &test) {
          return absl::c_none_of(named_, [&](const NamedMistake &each) {
            return each.test == test;
          });
        });
        only_tried_[path] = file.now;
      }
      for (const std::string &test : file.now) {
        cases.push_back(
            {.test = test, .file = path, .body = file.bodies[test]});
      }
    }
    return cases;
  }

  // The bodies of the cases of every test file of what `pin` names.
  absl::StatusOr<absl::btree_set<std::vector<std::string>>> BodiesAt(
      const Pin &pin) {
    // The checkout need not have the commit.
    RETURN_IF_ERROR(Ask({"git", "fetch", "-q", "--no-tags",
                         "--no-write-fetch-head", pin.remote, pin.commit})
                        .status());
    ASSIGN_OR_RETURN(std::string files, Ask({"git", "ls-tree", "-r",
                                             "--name-only", pin.commit}));
    absl::btree_set<std::vector<std::string>> bodies;
    for (const std::string &path : Lines(files)) {
      if (!IsTestFile(path)) continue;
      ASSIGN_OR_RETURN(
          std::string code,
          Ask({"git", "show", absl::StrCat(pin.commit, ":", path)}));
      for (std::vector<std::string> &body : BodiesOf(code)) {
        bodies.insert(std::move(body));
      }
    }
    return bodies;
  }

  // Takes from `cases` those that a module has which the project pinned at the
  // base, body for body: the project had them, so they only moved here.
  absl::Status DropMoved(std::vector<NewCase> &cases) {
    if (cases.empty()) return absl::OkStatus();
    std::vector<std::string> show = {"git", "show",
                                     absl::StrCat(base_, ":MODULE.bazel")};
    ASSIGN_OR_RETURN(groundrules::CommandResult module_file,
                     runner_->Run(show));
    // A base without one pins nothing.
    if (module_file.exit_code != 0) return absl::OkStatus();
    ASSIGN_OR_RETURN(std::vector<Pin> pins, PinsOf(module_file.output));
    for (const Pin &pin : pins) {
      if (cases.empty()) break;
      ASSIGN_OR_RETURN(auto bodies, BodiesAt(pin));
      size_t before = cases.size();
      std::erase_if(cases, [&](const NewCase &each) {
        return bodies.contains(each.body);
      });
      if (cases.size() < before) {
        say_(absl::StrCat(before - cases.size(),
                          " cases taken for moved from module ", pin.module,
                          " at ", pin.commit));
      }
    }
    return absl::OkStatus();
  }

  // The files of code among `expression`.
  absl::StatusOr<Names> CodeIn(std::string_view expression) {
    ASSIGN_OR_RETURN(Names files, Query(FilesIn(expression)));
    return OnlyCode(std::move(files));
  }

  static std::string FilesIn(std::string_view expression) {
    return absl::StrCat("kind('source file', ", expression,
                        ") intersect //...:*");
  }

  static Names OnlyCode(Names files) {
    absl::erase_if(
        files, [](const std::string &label) { return !IsCodeFile(label); });
    return files;
  }

  Names Changed(Names files) const {
    absl::erase_if(files, [&](const std::string &label) {
      std::string path = PathOf(label);
      return !changed_.contains(path) || elsewhere_.contains(path);
    });
    return files;
  }

  // What is changed only by commits that leave the test file `file` as it is.
  // In a batch of the queue, other pull requests have such commits, and their
  // code must not change what the tests of `file` are judged by.
  Names ChangedOnlyElsewhere(const std::string &file) const {
    Names with;
    Names without;
    for (const Names &commit : commits_) {
      Names &side = commit.contains(file) ? with : without;
      side.insert(commit.begin(), commit.end());
    }
    for (const std::string &path : with) without.erase(path);
    return without;
  }

  // The programs of unit tests that have `file`. `libraries` gets those that
  // hold it for them, if none has it itself: a set, as a query takes it.
  absl::StatusOr<Names> ProgramsWith(const std::string &file,
                                     std::string &libraries) {
    std::string direct = absl::StrCat("same_pkg_direct_rdeps(", file, ")");
    ASSIGN_OR_RETURN(Names programs, Query(ProgramsIn(direct)));
    auto is_no_test = [&](const std::string &program) {
      return !tests_.contains(TestOf(program));
    };
    absl::erase_if(programs, is_no_test);
    if (!programs.empty()) return programs;
    ASSIGN_OR_RETURN(
        Names libs,
        Query(absl::StrCat("kind('cc_library', ", direct, ")")));
    if (libs.empty()) return programs;
    libraries = SetOf(libs);
    ASSIGN_OR_RETURN(programs, QueryFar(ProgramsIn(absl::StrCat(
                                   "rdeps(//..., ", libraries, ", 1)"))));
    absl::erase_if(programs, is_no_test);
    return programs;
  }

  // The files that the unit test tests: of those that it uses directly, the
  // ones that the range changes. If it changes none, those of the programs that
  // the guest has, such as a daemon. If it changes none of them, those that are
  // used directly and have the name of the test, else what it changes further
  // off, or the rest that are not held only by testonly targets.
  //
  // Code for tests is tested by the test of its name. Other code for tests is
  // too if the range changes it and no code but such: a mistake in a helper
  // that one case alone calls would show any case to be alone.
  // `holder` has the cases: `program`, or the libraries that it links.
  absl::StatusOr<Names> ProductFiles(const std::string &holder,
                                     const std::string &program,
                                     const std::string &target) {
    ASSIGN_OR_RETURN(Names files,
                     CodeIn(absl::StrCat("deps(", holder, ", 2)")));
    Names helpers = TakeTestonly(files);
    Names tested = NamesakesOf(helpers, target);
    Names changed = Changed(files);
    if (changed.empty() && RunsInAGuest(program)) {
      ASSIGN_OR_RETURN(Names all, CodeIn(absl::StrCat("deps(", target, ")")));
      // Not the harness.
      absl::erase_if(all, [](std::string_view label) {
        return absl::StartsWith(label, "//test/") || IsTestonly(label);
      });
      changed = Changed(all);
    }
    if (!changed.empty()) {
      tested.merge(changed);
      return tested;
    }
    tested.merge(NamesakesOf(files, target));
    if (tested.empty() && !RunsInAGuest(program)) {
      // Such as of a program that the test runs, but not of one that only its
      // build runs: that has no mistake switched on.
      ASSIGN_OR_RETURN(Names all,
                       QueryFar(FilesIn(absl::StrCat("deps(", target, ")")),
                                {"--notool_deps"}));
      all = OnlyCode(std::move(all));
      TakeTestonly(all);
      tested = Changed(std::move(all));
      if (!tested.empty()) return tested;
    }
    tested.merge(Changed(helpers));
    if (!tested.empty() || files.empty()) return tested;
    return LeaveOutTestonly(std::move(files));
  }

  // Of the test `target` that the macro kernel_facts_test made, the paths of
  // those of `files` that only testonly targets hold. Such a
  // test reaches the kernel through them, so what a pinned case catches there
  // says nothing of what it claims. None of any other test: one of the product
  // must not pass for a pin while the product's code is not planted.
  absl::StatusOr<Names> HelpersOfKernelFacts(const std::string &target,
                                             const Names &files) {
    ASSIGN_OR_RETURN(Names made,
                     Query(absl::StrCat("attr(generator_function, "
                                        "'^kernel_facts_test$', ", target,
                                        ")")));
    Names helpers;
    if (made.empty()) return helpers;
    ASSIGN_OR_RETURN(Names product, LeaveOutTestonly(files));
    for (const std::string &label : files) {
      if (!product.contains(label)) helpers.insert(PathOf(label));
    }
    return helpers;
  }

  // Leaves out the files of `files` that only testonly targets hold.
  absl::StatusOr<Names> LeaveOutTestonly(Names files) {
    std::string set = SetOf(files);
    ASSIGN_OR_RETURN(
        Names only_testonly,
        Query(absl::StrCat("let libs = kind('^cc_', same_pkg_direct_rdeps(",
                           set, ")) in ", set,
                           " intersect (deps(attr(testonly, 1, $libs), 1) - "
                           "deps($libs - attr(testonly, 1, $libs), 1))")));
    absl::erase_if(files, [&](const std::string &label) {
      return only_testonly.contains(label);
    });
    return files;
  }

  // `target` and the next few unit tests that use one of `files` directly, and
  // none that reads the source, such as a lint. Without `target`, if it does
  // not run in this build.
  absl::StatusOr<Names> TestsOf(const Names &files, const std::string &target) {
    ASSIGN_OR_RETURN(
        Names programs,
        QueryFar(ProgramsIn(absl::StrCat("rdeps(//..., kind('cc_library', "
                                         "same_pkg_direct_rdeps(",
                                         SetOf(files), ")), 1)"))));
    absl::erase_if(programs, [&](std::string_view program) {
      std::string test = TestOf(program);
      return test == target || !tests_.contains(test);
    });
    RETURN_IF_ERROR(LeaveOutRebuilt(files, programs));
    RETURN_IF_ERROR(LeaveOutSlow(programs));
    std::vector<std::string> sorted(programs.begin(), programs.end());
    // Those of the package first.
    std::string package = target.substr(0, target.find(':') + 1);
    absl::c_stable_partition(sorted, [&](std::string_view program) {
      return absl::StartsWith(program, package);
    });
    Names users = {target};
    size_t programs_left = kMostTests;
    size_t guests_left = kMostGuestTests;
    size_t left_out = 0;
    for (const std::string &program : sorted) {
      std::string test = TestOf(program);
      size_t &left = RunsInAGuest(program) ? guests_left : programs_left;
      if (left == 0) {
        ++left_out;
        continue;
      }
      --left;
      if (RunsInAGuest(program)) guests_.insert(test);
      users.insert(test);
    }
    if (left_out > 0) {
      say_(absl::StrCat("not compared, as they are too many: ", left_out,
                        " other tests of the same code"));
    }
    return users;
  }

  // Takes out of `programs` those that have shards and are not small, or run in
  // a guest, which can be small and have shards that each take a minute. A test
  // runs here in one piece, once for each mistake, and one that is declared so
  // takes minutes in one: equivalence_test takes 6.
  absl::Status LeaveOutSlow(Names &programs) {
    if (programs.empty()) return absl::OkStatus();
    Names tests;
    Names guests;
    for (const std::string &program : programs) {
      std::string test = TestOf(program);
      if (RunsInAGuest(program)) guests.insert(test);
      tests.insert(std::move(test));
    }
    std::string small(kAreSmall);
    if (!guests.empty()) {
      small = absl::StrCat("(", small, " - ", SetOf(guests), ")");
    }
    ASSIGN_OR_RETURN(Names slow,
                     Query(absl::StrCat("let all = ", SetOf(tests), " in ",
                                        kHaveShards, " - ", small)));
    absl::erase_if(programs, [&](std::string_view program) {
      return slow.contains(TestOf(program));
    });
    if (!slow.empty()) {
      say_(absl::StrCat("not compared, as they are slow in one piece: ",
                        absl::StrJoin(slow, " ")));
    }
    return absl::OkStatus();
  }

  // Takes out of `programs` those that the build makes of what a program with
  // `files` in it wrote. Each mistake would have that made again, such as the
  // two kernels of bedrock's guests, which take 6 minutes.
  absl::Status LeaveOutRebuilt(const Names &files, Names &programs) {
    Names tests;
    for (const std::string &program : programs) tests.insert(TestOf(program));
    if (tests.empty()) return absl::OkStatus();
    std::string has_code =
        absl::StrCat("rdeps(deps(", SetOf(tests), "), ", SetOf(files), ")");
    ASSIGN_OR_RETURN(Names all, QueryFar(has_code));
    ASSIGN_OR_RETURN(Names linked, QueryFar(has_code, {"--notool_deps"}));
    std::vector<std::string> made;
    absl::c_set_difference(all, linked, std::back_inserter(made));
    Names rebuilt;
    for (size_t at = 0; at < made.size(); at += kMostLabels) {
      size_t end = std::min(made.size(), at + kMostLabels);
      Names part(made.begin() + static_cast<ptrdiff_t>(at),
                 made.begin() + static_cast<ptrdiff_t>(end));
      ASSIGN_OR_RETURN(Names some, QueryFar(absl::StrCat(
                                       SetOf(tests), " intersect rdeps(deps(",
                                       SetOf(tests), "), ", SetOf(part), ")")));
      rebuilt.merge(some);
    }
    if (rebuilt.empty()) return absl::OkStatus();
    say_(absl::StrCat(
        "not compared, as programs with this code build what they ",
        "use: ", rebuilt.size(), " other tests"));
    absl::erase_if(programs, [&](std::string_view program) {
      return rebuilt.contains(TestOf(program));
    });
    return absl::OkStatus();
  }

  // The proofs that are nearest to one of `files` in the graph of the build. If
  // they are too many, first those with the name of a file, then some of each
  // kind, as those of one kind have names that begin alike. Code that only the
  // programs of a proof use, and not the module that it proves, does not count:
  // each such proof would be built again, and could find nothing.
  absl::StatusOr<Names> ProofsOf(const Names &files) {
    Names nearest;
    for (int depth = kNearestProof; depth <= kFurthestProof; ++depth) {
      std::string near =
          absl::StrCat("rdeps(//..., ", SetOf(files), ", ", depth, ")");
      ASSIGN_OR_RETURN(
          Names proofs,
          QueryFar(
              absl::StrCat("let proofs = kind(planted_proof_test, ", near,
                           ") in kind(planted_proof_test, rdeps($proofs, "
                           "filter('_module[.]bc$', labels(data, $proofs)) "
                           "intersect ",
                           near, ", 1))"),
              {"--notool_deps"}));
      if (!nearest.empty() && proofs.size() > kMostProofs) break;
      nearest = std::move(proofs);
      if (nearest.size() > kMostProofs) break;
    }
    if (nearest.size() <= kMostProofs) return nearest;
    say_(absl::StrCat("not compared, as they are too many: ",
                      nearest.size() - kMostProofs, " proofs"));
    std::vector<std::string> named;
    std::vector<std::string> others;
    for (const std::string &proof : nearest) {
      bool is_named = absl::c_any_of(files, [&](std::string_view file) {
        file.remove_prefix(file.find(':') + 1);
        return absl::StrContains(proof, file.substr(0, file.rfind('.')));
      });
      (is_named ? named : others).push_back(proof);
    }
    named.resize(std::min(named.size(), kMostProofs));
    Names chosen(named.begin(), named.end());
    size_t left = kMostProofs - chosen.size();
    for (size_t i = 0; i < left; ++i) {
      chosen.insert(others[i * others.size() / left]);
    }
    return chosen;
  }

  // Takes out of `users` those that this machine does not run, and the manual
  // ones that fail, which nothing runs with the others. An error if another one
  // fails or gave no result, as nobody can say what it would catch. One that an
  // earlier call ran is not run again, as the code is what it was: no mistake
  // is planted now.
  absl::Status KeepWhatPasses(Names &users) {
    RETURN_IF_ERROR(RunAsTheyAre(users));
    RETURN_IF_ERROR(ExpectNoFailure(users));
    absl::erase_if(users, [&](const std::string &user) {
      return !seconds_of_.contains(user);
    });
    double longest = 0;
    for (const std::string &user : users) {
      longest = std::max(longest, seconds_of_.at(user));
    }
    cpu_seconds_ = GuardOf(kCpuRoom * longest, kMoreCpuSeconds);
    return absl::OkStatus();
  }

  // Has the status of each of `users` in `statuses_`, and how long it took in
  // `seconds_of_` if it passed.
  absl::Status RunAsTheyAre(Names users) {
    absl::erase_if(users, [&](const std::string &user) {
      return statuses_.contains(user);
    });
    if (users.empty()) return absl::OkStatus();
    std::vector<std::string> command =
        Bazel({"test", "--noshow_progress", "--keep_going", "--color=no",
               // With the log of one that fails, which says of a guest whether
               // its guard stopped it.
               "--test_output=errors", "--test_summary=short",
               "--skip_incompatible_explicit_targets",
               "--test_sharding_strategy=disabled",
               // Not the limit of the target, which is for one of its shards.
               absl::StrCat("--test_timeout=", kHangSeconds),
               // As in CommandOf.
               "--nocache_test_results", "--"});
    command.insert(command.end(), users.begin(), users.end());
    ASSIGN_OR_RETURN(groundrules::CommandResult result, runner_->Run(command));
    if (!absl::c_linear_search(kEndsOfTests, result.exit_code)) {
      return InternalErrorBuilder()
             << "cannot run the tests: " << result.output;
    }
    RETURN_IF_ERROR(ExpectResults(users, result.output));
    statuses_.merge(StatusesIn(result.output));
    static const absl::NoDestructor<RE2> kPassed(
        R"((?m)^(//\S+) +(?:\(cached\) )?PASSED in ([\d.]+)s)");
    std::string_view output = result.output;
    std::string test;
    double seconds = 0;
    while (RE2::FindAndConsume(&output, *kPassed, &test, &seconds)) {
      seconds_of_[test] = seconds;
    }
    return absl::OkStatus();
  }

  // How many mistakes to plant for `users`, by what is declared of them and not
  // by a time that a machine took: fewer if one runs in a guest, has shards or
  // is not small.
  absl::StatusOr<size_t> MostMistakes(const Names &users) {
    if (absl::c_any_of(users, [&](const std::string &user) {
          return guests_.contains(user);
        })) {
      return kFewMistakes;
    }
    ASSIGN_OR_RETURN(
        Names big,
        Query(absl::StrCat("let all = ", SetOf(users), " in ", kHaveShards,
                           " + ($all - ", kAreSmall, ")")));
    return big.empty() ? kMostMistakes : kFewMistakes;
  }

  // An error unless Bazel says of each of `users` how it is, and no guard of a
  // guest says that it stopped one.
  absl::Status ExpectResults(const Names &users,
                             std::string_view output) const {
    Names hung;
    std::string_view rest = output;
    std::string test;
    std::string_view log;
    while (RE2::FindAndConsume(&rest, TestLogPattern(), &test, &log)) {
      if (guests_.contains(test) && SaysHang(log)) hung.insert(test);
    }
    absl::btree_map<std::string, std::string> statuses = StatusesIn(output);
    std::vector<std::string> without;
    for (const std::string &user : users) {
      auto found = statuses.find(user);
      if (found == statuses.end()) {
        return InternalErrorBuilder()
               << "Bazel says nothing of " << user << ": " << output;
      }
      if (hung.contains(user)) {
        without.push_back(absl::StrCat(user, " (HANG-SUSPECTED)"));
      } else if (!IsResult(found->second)) {
        without.push_back(absl::StrCat(user, " (", found->second, ")"));
      }
    }
    return without.empty() ? absl::OkStatus() : NoResult(without);
  }

  // An error if one of `users` that is not manual fails as it is.
  absl::Status ExpectNoFailure(const Names &users) {
    Names failing;
    absl::c_copy_if(users, std::inserter(failing, failing.end()),
                    [&](const std::string &user) {
                      return statuses_[user] == "FAILED";
                    });
    if (failing.empty()) return absl::OkStatus();
    ASSIGN_OR_RETURN(Names manual,
                     Query(absl::StrCat("attr(tags, '\\bmanual\\b', ",
                                        SetOf(failing), ")")));
    absl::erase_if(failing, [&](const std::string &user) {
      return manual.contains(user);
    });
    if (failing.empty()) return absl::OkStatus();
    return FailedPreconditionErrorBuilder()
           << "could not say, as these tests fail as they are: "
           << absl::StrJoin(failing, ", ")
           << "; mend them, or run it again if one is flaky";
  }

  // What the new cases of a file are judged by.
  struct Trial {
    std::string target;  // the unit test that has the file
    Names files;         // what it tests
    Names others;
    Names proofs;
    PlantedFiles planted;
    size_t most = 0;  // mistakes in one build
  };

  // Judges by the unit test of `program`, whose cases `holder` has, or by
  // nothing, and then `why` says why. An error if it could be, but not now.
  absl::StatusOr<std::optional<Trial>> TrialOf(const std::string &holder,
                                               const std::string &program,
                                               size_t cases,
                                               std::string &why,
                                               bool &uses_code) {
    std::string target = TestOf(program);
    ASSIGN_OR_RETURN(Names files, ProductFiles(holder, program, target));
    if (files.empty()) {
      why = absl::StrCat("not judged, as it uses no code directly: ", target);
      return std::nullopt;
    }
    uses_code = true;
    guests_.clear();
    if (RunsInAGuest(program)) guests_.insert(target);
    ASSIGN_OR_RETURN(Names users, TestsOf(files, target));
    RETURN_IF_ERROR(KeepWhatPasses(users));
    if (!users.contains(target)) {
      why = absl::StrCat(statuses_[target] == "SKIPPED"
                             ? "not judged, as it does not run on this machine: "
                             : "not judged, as it is manual and fails here: ",
                         target);
      return std::nullopt;
    }
    ASSIGN_OR_RETURN(size_t most, MostMistakes(users));
    say_(absl::StrCat(target, ": ", cases, " new cases, beside ",
                      users.size() - 1, " other tests of ",
                      absl::StrJoin(files, " ")));
    ASSIGN_OR_RETURN(PlantedFiles planted, MistakesOf(files));
    ASSIGN_OR_RETURN(Names proofs, ProofsOf(files));
    users.erase(target);
    return Trial{.target = std::move(target),
                 .files = std::move(files),
                 .others = std::move(users),
                 .proofs = std::move(proofs),
                 .planted = std::move(planted),
                 .most = most};
  }

  // The cases that each of `programs` runs and passes as it is, if it ran.
  absl::StatusOr<absl::btree_map<std::string, Names>> CasesRunBy(
      const Names &programs) {
    std::vector<std::string> command = Bazel(
        {"test", "--noshow_progress", "--keep_going", "--color=no",
         "--test_output=all", "--test_summary=short",
         "--skip_incompatible_explicit_targets",
         "--test_sharding_strategy=disabled",
         absl::StrCat("--test_timeout=", kHangSeconds),
         // As in CommandOf.
         "--nocache_test_results", "--"});
    for (const std::string &program : programs) {
      command.push_back(TestOf(program));
    }
    ASSIGN_OR_RETURN(groundrules::CommandResult result, runner_->Run(command));
    if (!absl::c_linear_search(kEndsOfTests, result.exit_code)) {
      return InternalErrorBuilder()
             << "cannot run the tests: " << result.output;
    }
    absl::btree_map<std::string, std::string_view> logs;
    std::string_view rest = result.output;
    std::string test;
    std::string_view log;
    while (RE2::FindAndConsume(&rest, TestLogPattern(), &test, &log)) {
      logs[test] = log;
    }
    absl::btree_map<std::string, Names> run_by;
    for (const std::string &program : programs) {
      auto found = logs.find(TestOf(program));
      if (found == logs.end()) continue;
      CaseResults cases;
      AddCaseResults(found->second, cases);
      Names &runs = run_by[program];
      for (const auto &[name, how] : cases) {
        if (!how.failed) runs.insert(name);
      }
    }
    return run_by;
  }

  // As few programs of `run_by` as run all of `tests` that any of them runs,
  // the one that runs the most first.
  static std::vector<std::string> FewThatRunAll(
      const absl::btree_map<std::string, Names> &run_by,
      const std::vector<std::string> &tests) {
    Names missing(tests.begin(), tests.end());
    std::vector<std::string> few;
    for (;;) {
      std::string best;
      std::vector<std::string> most;
      for (const auto &[program, runs] : run_by) {
        std::vector<std::string> both;
        absl::c_set_intersection(runs, missing, std::back_inserter(both));
        if (both.size() > most.size()) {
          best = program;
          most = std::move(both);
        }
      }
      if (most.empty()) return few;
      for (const std::string &test : most) missing.erase(test);
      few.push_back(best);
    }
  }

  // The order in which to judge `tests` by `programs`. A program may leave
  // cases out, as one that injects a fault into a single case does, and would
  // then be planted in vain. So if the first does not run them all, each is
  // run once as it is: first come as few as run all that any runs, and
  // `needed` gets how many those are. Then the others that run one, and those
  // that did not run here. Those that run none of them are left out.
  absl::StatusOr<std::vector<std::string>> ByWhatTheyRun(
      const Names &programs, const std::vector<std::string> &tests,
      size_t &needed) {
    std::vector<std::string> by_name(programs.begin(), programs.end());
    if (programs.size() < 2) return by_name;
    ASSIGN_OR_RETURN(auto first, CasesRunBy({by_name.front()}));
    const Names &of_first = first[by_name.front()];
    if (absl::c_all_of(tests, [&](const std::string &test) {
          return of_first.contains(test);
        })) {
      return by_name;
    }
    ASSIGN_OR_RETURN(auto run_by, CasesRunBy(programs));
    std::vector<std::string> ordered = FewThatRunAll(run_by, tests);
    // Nothing is known then.
    if (ordered.empty()) return by_name;
    needed = ordered.size();
    Names wanted(tests.begin(), tests.end());
    Names taken(ordered.begin(), ordered.end());
    std::vector<std::string> not_run;
    for (const std::string &program : programs) {
      if (taken.contains(program)) continue;
      auto found = run_by.find(program);
      if (found == run_by.end()) {
        not_run.push_back(program);
      } else if (absl::c_any_of(found->second, [&](const std::string &name) {
                   return wanted.contains(name);
                 })) {
        ordered.push_back(program);
      }
    }
    ordered.insert(ordered.end(), not_run.begin(), not_run.end());
    return ordered;
  }

  // Judges the new cases `tests` of `file` by a unit test that has it. Those
  // of which no planted mistake says anything there are tried in the next one,
  // which may run what the first leaves out.
  absl::Status JudgeFile(const std::string &file,
                         std::vector<std::string> tests,
                         std::vector<Unproven> &unproven) {
    elsewhere_ = ChangedOnlyElsewhere(file);
    judged_file_ = file;
    std::string libraries;
    ASSIGN_OR_RETURN(Names programs, ProgramsWith(file, libraries));
    std::string why =
        absl::StrCat("not judged, as no unit test has it: ", file);
    std::vector<Pending> unseen;
    size_t judged_by = 0;
    size_t needed = 0;
    bool uses_code = false;
    ASSIGN_OR_RETURN(std::vector<std::string> ordered,
                     ByWhatTheyRun(programs, tests, needed));
    for (size_t at = 0; at < ordered.size(); ++at) {
      const std::string &program = ordered[at];
      if (tests.empty() || (at >= needed && judged_by >= kMostPrograms)) break;
      ASSIGN_OR_RETURN(
          std::optional<Trial> trial,
          TrialOf(libraries.empty() ? program : libraries, program,
                  tests.size(), why, uses_code));
      if (!trial) continue;
      ++judged_by;
      ASSIGN_OR_RETURN(std::vector<Pending> pending,
                       JudgeBy(*trial, only_tried_[file], tests));
      tests.clear();
      unseen.clear();
      for (Pending &each : pending) {
        if (MayBeSeenByAnother(each)) {
          tests.push_back(each.found.test);
          unseen.push_back(std::move(each));
        } else {
          unproven.push_back(VerdictOf(std::move(each)));
        }
      }
    }
    if (judged_by == 0) {
      LeaveUnjudged(std::move(why), ordered, uses_code, tests);
    }
    for (Pending &each : unseen) {
      unproven.push_back(VerdictOf(std::move(each)));
    }
    return absl::OkStatus();
  }

  // Says `why` no test of `programs` judges `tests`, and keeps of which of
  // them no line can be tried, on any machine, as their test uses no code.
  void LeaveUnjudged(std::string why, const std::vector<std::string> &programs,
                     bool uses_code, const std::vector<std::string> &tests) {
    NotJudged(std::move(why));
    if (programs.empty() || uses_code) return;
    for (const std::string &test : tests) {
      without_code_[test] = TestOf(programs.back());
    }
  }

  // Those of `tests` that may repeat another check, by `trial`, and those
  // whose line is untrue. Of one in `only_tried` nothing but the line counts.
  absl::StatusOr<std::vector<Pending>> JudgeBy(
      Trial &trial, const Names &only_tried,
      const std::vector<std::string> &tests) {
    std::vector<Pending> pending;
    pending.reserve(tests.size());
    for (const std::string &test : tests) {
      pending.emplace_back();
      pending.back().found.test = test;
      pending.back().found.target = trial.target;
    }
    auto is_done = [&, has_others = !trial.others.empty()](
                       const Pending &each) {
      if (only_tried.contains(each.found.test)) return IsOpen(each);
      return IsAlone(each, has_others);
    };
    bool is_first = true;
    guarded_.clear();
    ASSIGN_OR_RETURN(excused_,
                     HelpersOfKernelFacts(trial.target, trial.files));
    ASSIGN_OR_RETURN(std::vector<PlantedFiles> parts,
                     Parts(trial.planted, trial.most, tests));
    for (PlantedFiles &part : parts) {
      absl::Status judged = JudgePart(part, trial, pending);
      // What comes next would judge the mistakes of a file that keeps them.
      for (const auto &[path, planted] : part) {
        judged.Update(WriteStringToFile(InTree(path), planted.text));
      }
      RETURN_IF_ERROR(judged);
      // Before any is left out: a line is tried also of one that is alone.
      if (is_first) RETURN_IF_ERROR(TryNamed(trial, only_tried, pending));
      std::erase_if(pending, is_done);
      is_first = false;
      // More mistakes say nothing of one that no mistake is seen by.
      if (absl::c_all_of(pending,
                         [](const Pending &each) { return each.unseen; })) {
        break;
      }
    }
    RETURN_IF_ERROR(ExpectNoGuard(pending));
    return pending;
  }

  // An error if a guard stopped a run, and a case of `pending` that planted
  // mistakes are seen by is not shown to be alone without it.
  absl::Status ExpectNoGuard(const std::vector<Pending> &pending) const {
    std::vector<std::string> cases;
    for (const Pending &each : pending) {
      // One with an untrue line is refused whatever the run would have said.
      // One that a line pins to the kernel passes for it if it caught nothing,
      // which its own runs say alone: what hung besides it does not matter.
      bool passes_for_it = each.passed_all && pinned_.contains(each.found.test);
      if (IsOpen(each) && !passes_for_it) cases.push_back(each.found.test);
    }
    if (guarded_.empty() || cases.empty()) return absl::OkStatus();
    return FailedPreconditionErrorBuilder()
           << "could not say, as a hang guard stopped runs with planted "
              "mistakes ("
           << absl::StrJoin(guarded_, "; ")
           << "), and without them these may repeat a check: "
           << absl::StrJoin(cases, ", ")
           << "; run it again, or name a mistake that it alone catches in a "
              "Catches line";
  }

  // Plants the mistakes of `part`, and leaves for each new case the checks that
  // catch all of them that it catches. Leaves the mistakes in the files.
  absl::Status JudgePart(PlantedFiles &part, const Trial &trial,
                         std::vector<Pending> &pending) {
    Names tests = trial.others;
    tests.insert(trial.target);
    RETURN_IF_ERROR(BuildPlanted(part, tests));
    std::vector<int> all;
    for (int number = 1; number <= planted_; ++number) all.push_back(number);
    ASSIGN_OR_RETURN(Outcomes own, RunAll({trial.target}, all, Kind::kTests));
    say_(absl::StrCat("mistakes planted: ", planted_));
    RETURN_IF_ERROR(NarrowByOwn(
        [&](const Pending &each) {
          return !MayRepeat(own.records, each.found.test).empty();
        },
        own, pending));
    RETURN_IF_ERROR(
        NarrowBy(trial.others, Kind::kTests, &Pending::others, pending));
    auto may_repeat_others = [](const Pending &each) {
      return each.others && !each.others->empty();
    };
    if (HasCutOff(may_repeat_others, own, pending)) {
      RETURN_IF_ERROR(NarrowByOwn(may_repeat_others, own, pending));
      RETURN_IF_ERROR(
          NarrowBy(trial.others, Kind::kTests, &Pending::others, pending));
    }
    RETURN_IF_ERROR(JudgeByProofs(trial.proofs, own, pending));
    for (Pending &each : pending) {
      if (!own.records.contains(each.found.test)) continue;
      each.found.caught += static_cast<int>(each.caught.size());
      each.found.planted += planted_;
    }
    return absl::OkStatus();
  }

  // Leaves for each new case the `proofs` that find all that it catches, by
  // `own`, of its test.
  absl::Status JudgeByProofs(const Names &proofs, Outcomes &own,
                             std::vector<Pending> &pending) {
    bool has_caught = absl::c_any_of(
        pending, [](const Pending &each) { return !each.caught.empty(); });
    if (proofs.empty() || !has_caught) return absl::OkStatus();
    ASSIGN_OR_RETURN(auto mistakes_of, MistakesOfProofs(proofs));
    RETURN_IF_ERROR(NarrowByProofs(mistakes_of, pending));
    auto may_repeat_proofs = [](const Pending &each) {
      return each.proofs && !each.proofs->empty();
    };
    if (!HasCutOff(may_repeat_proofs, own, pending)) return absl::OkStatus();
    RETURN_IF_ERROR(NarrowByOwn(may_repeat_proofs, own, pending));
    return NarrowByProofs(mistakes_of, pending);
  }

  using IsOfInterest = absl::FunctionRef<bool(const Pending &)>;

  // Whether a case of `pending` that is `of_interest` did not run with one of
  // the mistakes, as a case before it ended the program.
  static bool HasCutOff(IsOfInterest of_interest, const Outcomes &own,
                        const std::vector<Pending> &pending) {
    return absl::c_any_of(pending, [&](const Pending &each) {
      return of_interest(each) &&
             absl::c_any_of(own.cut_off, [&](const auto &cut) {
               return cut.first.first == each.found.test;
             });
    });
  }

  // Takes what the cases of `pending` and those beside them did, by `own`, of
  // their test. Those that are `of_interest` run first with the mistakes that
  // they did not come to, and then so do the cases that may repeat one.
  absl::Status NarrowByOwn(IsOfInterest of_interest, Outcomes &own,
                           std::vector<Pending> &pending) {
    Names open;
    for (const Pending &each : pending) {
      const std::string &test = each.found.test;
      if (own.records.contains(test) && of_interest(each)) open.insert(test);
    }
    RETURN_IF_ERROR(RunCutOff(
        [&](const std::string &test, int) { return open.contains(test); },
        own));
    absl::btree_set<std::pair<std::string, int>> wanted;
    for (const std::string &test : open) {
      AddWanted(MayRepeat(own.records, test), own.records[test].caught, wanted);
    }
    RETURN_IF_ERROR(
        RunCutOff([&](const std::string &test,
                      int mistake) { return wanted.contains({test, mistake}); },
                  own));
    for (Pending &each : pending) {
      const std::string &test = each.found.test;
      auto record = own.records.find(test);
      // With none planted, it fails, is skipped or does not run.
      if (record == own.records.end()) {
        each.unseen = true;
        continue;
      }
      each.caught = record->second.caught;
      each.found.caught_own |= absl::c_any_of(
          each.caught, [&](int number) { return counted_.contains(number); });
      each.passed_all &= absl::c_includes(record->second.missed, counted_);
      std::vector<std::string> same = MayRepeat(own.records, test);
      Narrow(each.own, Names(same.begin(), same.end()));
    }
    return absl::OkStatus();
  }

  // Adds each of `tests` with each of `mistakes` to `wanted`.
  static void AddWanted(const std::vector<std::string> &tests,
                        const absl::btree_set<int> &mistakes,
                        absl::btree_set<std::pair<std::string, int>> &wanted) {
    for (const std::string &test : tests) {
      for (int mistake : mistakes) wanted.emplace(test, mistake);
    }
  }

  // Runs again what `is_wanted` says yes of among the cases that are cut off in
  // `outcomes`, each time without those that ended the program before them.
  absl::Status RunCutOff(
      absl::FunctionRef<bool(const std::string &test, int mistake)> is_wanted,
      Outcomes &outcomes) {
    for (;;) {
      Names users;
      Names tests;
      absl::btree_set<int> mistakes;
      for (const auto &[what, cut_in] : outcomes.cut_off) {
        const auto &[test, mistake] = what;
        if (!is_wanted(test, mistake)) continue;
        if (mistakes.size() == kMostNumbers && !mistakes.contains(mistake)) {
          continue;
        }
        users.insert(cut_in.begin(), cut_in.end());
        tests.insert(test);
        mistakes.insert(mistake);
      }
      if (tests.empty()) return absl::OkStatus();
      tests = FirstThatFit(tests, users);
      say_(absl::StrCat("run again with ", mistakes.size(),
                        " of the mistakes, as the program ended before them: ",
                        absl::StrJoin(tests, ", ")));
      ASSIGN_OR_RETURN(Outcomes again,
                       RunAll(users, {mistakes.begin(), mistakes.end()},
                              Kind::kTests, FilterOfAll(tests)));
      absl::erase_if(again.cut_off, [&](const auto &cut) {
        return !outcomes.cut_off.contains(cut.first);
      });
      size_t asked = absl::erase_if(outcomes.cut_off, [&](const auto &cut) {
        return tests.contains(cut.first.first) &&
               mistakes.contains(cut.first.second);
      });
      // Then no run says more, as when the program ends before its cases.
      if (again.cut_off.size() == asked) again.cut_off.clear();
      AddOutcomes(std::move(again), outcomes);
    }
  }

  // Those of `tests` that one run of `users` can name, at least one.
  Names FirstThatFit(const Names &tests, const Names &users) const {
    bool has_guest = absl::c_any_of(
        users, [&](const std::string &user) { return guests_.contains(user); });
    if (!has_guest) return tests;
    Names first;
    size_t length = 0;
    for (const std::string &test : tests) {
      length += FilterOf(test).size() + 1;
      if (!first.empty() && length > kMostFilter) break;
      first.insert(test);
    }
    return first;
  }

  static void AddOutcomes(Outcomes more, Outcomes &outcomes) {
    for (auto &[test, record] : more.records) {
      CaseRecord &all = outcomes.records[test];
      all.caught.merge(record.caught);
      all.missed.merge(record.missed);
    }
    outcomes.cut_off.merge(more.cut_off);
  }

  // Runs only the proofs that have all the mistakes that a case catches.
  absl::Status NarrowByProofs(
      const absl::btree_map<std::string, absl::btree_set<int>> &mistakes_of,
      std::vector<Pending> &pending) {
    Names users;
    for (Pending &each : pending) {
      if (each.caught.empty()) continue;
      Names same;
      for (const auto &[proof, mistakes] : mistakes_of) {
        // One that has nothing of a mistake cannot find it.
        if (absl::c_includes(mistakes, each.caught)) {
          same.insert(CaseOfProof(proof));
        }
      }
      Narrow(each.proofs, same);
      Names left = each.proofs.value_or(Names());
      for (const auto &[proof, mistakes] : mistakes_of) {
        if (left.contains(CaseOfProof(proof))) users.insert(proof);
      }
    }
    return NarrowBy(users, Kind::kProofs, &Pending::proofs, pending);
  }

  // Runs `users` with the mistakes that the cases catch, some at a time, until
  // each case has caught one that no other did, or all are tried.
  absl::Status NarrowBy(const Names &users, Kind kind,
                        std::optional<Names> Pending::*names,
                        std::vector<Pending> &pending) {
    if (users.empty()) return absl::OkStatus();
    size_t at_once = kind == Kind::kTests ? kTriedAtOnce : kTriedAtOnceByProofs;
    absl::btree_set<int> tried;
    Outcomes all;
    for (;;) {
      absl::btree_set<int> next = NextToTry(pending, names, tried, at_once);
      if (next.empty()) break;
      ASSIGN_OR_RETURN(Outcomes outcomes,
                       RunAll(users, {next.begin(), next.end()}, kind));
      tried.insert(next.begin(), next.end());
      NarrowByRecords(next, names, outcomes.records, pending);
      AddOutcomes(std::move(outcomes), all);
    }
    absl::btree_set<std::pair<std::string, int>> wanted;
    for (const Pending &each : pending) {
      Names left = (each.*names).value_or(Names());
      AddWanted({left.begin(), left.end()}, each.caught, wanted);
    }
    RETURN_IF_ERROR(
        RunCutOff([&](const std::string &test,
                      int mistake) { return wanted.contains({test, mistake}); },
                  all));
    NarrowByRecords(tried, names, all.records, pending);
    return absl::OkStatus();
  }

  // Leaves in `names` the cases of `records`, of runs of `mistakes`, that miss
  // nothing which the case catches.
  static void NarrowByRecords(const absl::btree_set<int> &mistakes,
                              std::optional<Names> Pending::*names,
                              CaseRecords &records,
                              std::vector<Pending> &pending) {
    for (Pending &each : pending) {
      CaseRecord own;
      absl::c_set_intersection(each.caught, mistakes,
                               std::inserter(own.caught, own.caught.end()));
      if (own.caught.empty()) continue;
      records[each.found.test] = std::move(own);
      std::vector<std::string> same = MayRepeat(records, each.found.test);
      records.erase(each.found.test);
      Narrow(each.*names, Names(same.begin(), same.end()));
    }
  }

  // About `at_once` mistakes that each case catches and that are not yet tried,
  // unless it is settled by `names`.
  static absl::btree_set<int> NextToTry(std::span<const Pending> pending,
                                        std::optional<Names> Pending::*names,
                                        const absl::btree_set<int> &tried,
                                        size_t at_once) {
    absl::btree_set<int> next;
    for (const Pending &each : pending) {
      const std::optional<Names> &may_repeat = each.*names;
      if (may_repeat && may_repeat->empty()) continue;
      std::vector<int> left;
      absl::c_set_difference(each.caught, tried, std::back_inserter(left));
      // From all of the code, not only where it starts.
      size_t step = (left.size() / at_once) + 1;
      for (size_t at = 0; at < left.size(); at += step) next.insert(left[at]);
    }
    while (next.size() > kMostNumbers) next.erase(std::prev(next.end()));
    return next;
  }

  // Which of the planted mistakes each of `proofs` has. Not of one that cannot
  // be made with them.
  absl::StatusOr<absl::btree_map<std::string, absl::btree_set<int>>>
  MistakesOfProofs(const Names &proofs) {
    std::vector<std::string> command =
        Bazel({"test", "--noshow_progress", "--keep_going", "--color=no",
               "--test_output=all", "--test_summary=short",
               "--test_arg=--planted_list=1", std::string(kNoChecks), "--"});
    command.insert(command.end(), proofs.begin(), proofs.end());
    ASSIGN_OR_RETURN(groundrules::CommandResult result, runner_->Run(command));
    if (!absl::c_linear_search(kEndsOfTests, result.exit_code)) {
      return InternalErrorBuilder()
             << "cannot list the mistakes of the proofs: " << result.output;
    }
    static const absl::NoDestructor<RE2> kMistakes(
        R"((?m)^Proof\.(\w+) has the mistakes:([ \d]*)$)");
    absl::btree_map<std::string, absl::btree_set<int>> of_case;
    std::string_view output = result.output;
    std::string name;
    std::string_view numbers;
    while (RE2::FindAndConsume(&output, *kMistakes, &name, &numbers)) {
      absl::btree_set<int> &mistakes = of_case[absl::StrCat("Proof.", name)];
      static const absl::NoDestructor<RE2> kNumber(R"((\d+))");
      int number = 0;
      while (RE2::FindAndConsume(&numbers, *kNumber, &number)) {
        mistakes.insert(number);
      }
    }
    absl::btree_map<std::string, std::string> statuses =
        StatusesIn(result.output);
    absl::btree_map<std::string, absl::btree_set<int>> mistakes_of;
    std::vector<std::string> without;
    for (const std::string &proof : proofs) {
      auto found = of_case.find(CaseOfProof(proof));
      if (found == of_case.end()) {
        // Not to build is how one cannot be made.
        auto status = statuses.find(proof);
        if (status != statuses.end() && status->second != "FAILED TO BUILD" &&
            !IsResult(status->second)) {
          without.push_back(absl::StrCat(proof, " (", status->second, ")"));
        }
        say_(absl::StrCat("not compared, as it cannot be made: ", proof));
        continue;
      }
      mistakes_of[proof] = found->second;
    }
    if (!without.empty()) return NoResult(without);
    return mistakes_of;
  }

  absl::StatusOr<PlantedFiles> MistakesOf(const Names &files) const {
    PlantedFiles planted;
    for (const std::string &label : files) {
      Planted &file = planted[PathOf(label)];
      ASSIGN_OR_RETURN(file.text, ReadFileToString(InTree(PathOf(label))));
      file.mistakes = FindMistakes(file.text);
    }
    return planted;
  }

  // The path of its file, and a mistake.
  using Located = std::pair<std::string, const SwitchedMistake *absl_nonnull>;

  // The lines that the range adds to `path`, if it is not changed only
  // elsewhere.
  absl::btree_set<int> AddedTo(const std::string &path) const {
    absl::btree_set<int> lines;
    if (elsewhere_.contains(path)) return lines;
    if (auto found = added_.find(path); found != added_.end()) {
      for (const ChangedLine &line : found->second) lines.insert(line.number);
    }
    return lines;
  }

  // Of each line of `path`, the commit that wrote it last. For a line that no
  // commit of the range wrote, that is one from before the range.
  absl::StatusOr<absl::btree_map<int, std::string>> CommitsOfLines(
      const std::string &path) {
    ASSIGN_OR_RETURN(std::string blame,
                     Ask({"git", "blame", "--porcelain",
                          absl::StrCat(base_, "..HEAD"), "--", path}));
    static const absl::NoDestructor<RE2> kLine(
        R"((?m)^([0-9a-f]{40}) \d+ (\d+))");
    absl::btree_map<int, std::string> commits;
    std::string_view rest = blame;
    std::string commit;
    int line = 0;
    while (RE2::FindAndConsume(&rest, *kLine, &commit, &line)) {
      commits[line] = commit;
    }
    return commits;
  }

  // The commits that add one of `tests`, cases of the file that is judged.
  absl::StatusOr<std::vector<std::string>> CommitsThatAdd(
      const std::vector<std::string> &tests) {
    ASSIGN_OR_RETURN(auto commits, CommitsOfLines(judged_file_));
    absl::btree_set<std::string> adding;
    for (const std::string &test : tests) {
      adding.insert(commits[case_lines_[{judged_file_, test}]]);
    }
    return std::vector<std::string>(adding.begin(), adding.end());
  }

  // For each of `added`, mistakes on lines that the range adds, the commit that
  // wrote the first of those lines.
  absl::StatusOr<std::vector<std::string>> CommitsOf(
      const std::vector<Located> &added) {
    absl::btree_map<std::string, absl::btree_map<int, std::string>> by_path;
    std::vector<std::string> of;
    of.reserve(added.size());
    for (const auto &[path, mistake] : added) {
      if (!by_path.contains(path)) {
        ASSIGN_OR_RETURN(by_path[path], CommitsOfLines(path));
      }
      absl::btree_set<int> lines = AddedTo(path);
      of.push_back(by_path[path][*lines.lower_bound(mistake->first_line)]);
    }
    return of;
  }

  // The places of the mistakes of which `of` says the commits: first one in
  // turn from each of `turns`, then the rest as they come.
  static std::vector<size_t> InTurn(const std::vector<std::string> &of,
                                    const std::vector<std::string> &turns) {
    using Queue = std::vector<size_t>;
    absl::FixedArray<Queue> queues(turns.size());
    std::vector<size_t> rest;
    for (size_t at = 0; at < of.size(); ++at) {
      auto turn = static_cast<size_t>(absl::c_find(turns, of[at]) -
                                      turns.begin());
      (turn < turns.size() ? queues[turn] : rest).push_back(at);
    }
    std::vector<size_t> order;
    order.reserve(of.size());
    for (size_t next = 0; order.size() + rest.size() < of.size(); ++next) {
      for (const Queue &queue : queues) {
        if (next < queue.size()) order.push_back(queue[next]);
      }
    }
    order.insert(order.end(), rest.begin(), rest.end());
    return order;
  }

  // `added`, the mistakes on the lines that the range adds, of which only
  // `room` can be planted: first in turn from the commits that add one of
  // `tests`, so that the files that come first do not take all the room. Says
  // of each commit how many of its mistakes are among those.
  absl::StatusOr<std::vector<Located>> ShareOut(
      const std::vector<Located> &added, size_t room,
      const std::vector<std::string> &tests) {
    ASSIGN_OR_RETURN(std::vector<std::string> turns, CommitsThatAdd(tests));
    ASSIGN_OR_RETURN(std::vector<std::string> of, CommitsOf(added));
    std::vector<Located> shared;
    shared.reserve(added.size());
    // Of each commit, those that are among the first `room`, and all.
    absl::btree_map<std::string, std::pair<int, int>> counts;
    for (size_t at : InTurn(of, turns)) {
      auto &[planted, all] = counts[of[at]];
      planted += shared.size() < room ? 1 : 0;
      ++all;
      shared.push_back(added[at]);
    }
    for (const auto &[commit, count] : counts) {
      say_(absl::StrFormat(
          "commit %.8s: %d of the %d mistakes on its lines are to be planted",
          commit, count.first, count.second));
    }
    return shared;
  }

  // Those on lines that the range adds first, shared out among its commits if
  // the parts have no room for all, and then such that each `most` of them are
  // of all the code.
  absl::StatusOr<std::vector<Located>> InOrder(
      const PlantedFiles &all, size_t most,
      const std::vector<std::string> &tests) {
    std::vector<Located> added;
    std::vector<Located> others;
    for (const auto &[path, file] : all) {
      absl::btree_set<int> lines = AddedTo(path);
      for (const SwitchedMistake &mistake : file.mistakes) {
        auto line = lines.lower_bound(mistake.first_line);
        bool is_added = line != lines.end() && *line <= mistake.last_line;
        (is_added ? added : others).emplace_back(path, &mistake);
      }
    }
    size_t step = ((added.size() + others.size()) / most) + 1;
    if (added.size() > kMostParts * most) {
      ASSIGN_OR_RETURN(added, ShareOut(added, kMostParts * most, tests));
    }
    for (size_t start = 0; start < step; ++start) {
      for (size_t at = start; at < others.size(); at += step) {
        added.push_back(others[at]);
      }
    }
    return added;
  }

  // The mistakes of `all` in parts of up to `most`, at least one. No more than
  // kMostParts, so some mistakes may be in none.
  absl::StatusOr<std::vector<PlantedFiles>> Parts(
      const PlantedFiles &all, size_t most,
      const std::vector<std::string> &tests) {
    ASSIGN_OR_RETURN(std::vector<Located> mistakes, InOrder(all, most, tests));
    std::vector<PlantedFiles> parts(
        std::clamp<size_t>((mistakes.size() + most - 1) / most, 1, kMostParts),
        all);
    for (PlantedFiles &part : parts) {
      for (auto &[path, file] : part) file.mistakes.clear();
    }
    size_t taken = std::min(mistakes.size(), parts.size() * most);
    for (size_t at = 0; at < taken; ++at) {
      const auto &[path, mistake] = mistakes[at];
      parts[at / most][path].mistakes.push_back(*mistake);
    }
    for (PlantedFiles &part : parts) {
      for (auto &[path, file] : part) {
        // Their order in the file, by which DropRefused finds the next one.
        absl::c_stable_sort(file.mistakes, [](const SwitchedMistake &a,
                                              const SwitchedMistake &b) {
          return a.start < b.start;
        });
      }
    }
    return parts;
  }

  // Numbers the mistakes of `planted`, writes each file with them switched, and
  // keeps which numbers count against a pin.
  absl::Status WriteSwitched(PlantedFiles &planted) {
    planted_ = 0;
    planted_names_.clear();
    counted_.clear();
    for (auto &[path, file] : planted) {
      for (SwitchedMistake &mistake : file.mistakes) {
        mistake.number = ++planted_;
        if (!excused_.contains(path)) counted_.insert(planted_);
        planted_names_.push_back(
            absl::StrCat(path, ":", mistake.first_line, ": ",
                         kDoes[static_cast<size_t>(mistake.kind)]));
      }
      RETURN_IF_ERROR(WriteStringToFile(
          InTree(path), WithSwitches(file.text, file.mistakes,
                                     {.cpu_seconds = cpu_seconds_})));
    }
    return absl::OkStatus();
  }

  // Leaves the mistakes in the files, but not those that do not compile.
  absl::Status BuildPlanted(PlantedFiles &planted, const Names &users) {
    for (int build = 0; build < kMostBuilds; ++build) {
      RETURN_IF_ERROR(WriteSwitched(planted));
      std::vector<std::string> command =
          Bazel({"build", "--noshow_progress", "--keep_going", "--color=no",
                 // Every error at once, and none of a planted condition.
                 "--copt=-ferror-limit=0", std::string(kNoChecks), "--"});
      command.insert(command.end(), users.begin(), users.end());
      ASSIGN_OR_RETURN(groundrules::CommandResult result,
                       runner_->Run(command));
      if (result.exit_code == 0) return absl::OkStatus();
      std::vector<std::string> dropped;
      for (auto &[path, file] : planted) {
        for (const SwitchedMistake &mistake : DropRefused(
                 file.text, ErrorLines(result.output, path),
                 build < kExactBuilds ? 0 : 1 << build, file.mistakes)) {
          dropped.push_back(absl::StrCat("left out: ", path, ", ",
                                         Describe(file.text, mistake)));
        }
      }
      if (dropped.empty()) {
        return InternalErrorBuilder()
               << "does not build with the mistakes: " << result.output;
      }
      say_(absl::StrCat("left out, as they do not compile: ", dropped.size()));
      absl::c_for_each(dropped, say_);
    }
    return InternalErrorBuilder()
           << "still does not build after " << kMostBuilds << " tries";
  }

  // Whether the switch of such a mistake can be of another type than the code,
  // which then does not compile where the compiler asks for that type.
  static bool CanChangeAType(const SwitchedMistake &mistake) {
    return mistake.kind == MistakeKind::kDefault ||
           mistake.kind == MistakeKind::kEmpty ||
           mistake.kind == MistakeKind::kOther ||
           mistake.kind == MistakeKind::kFewer;
  }

  // Places in the mistakes of a file.
  using Places = absl::btree_set<size_t>;

  // Adds to `gone` those of `mistakes` that `is_one` says yes of. Whether there
  // is one.
  template <typename IsOne>
  static bool Take(const std::vector<SwitchedMistake> &mistakes, Places &gone,
                   IsOne is_one) {
    bool any = false;
    for (size_t at = 0; at < mistakes.size(); ++at) {
      if (!is_one(mistakes[at])) continue;
      gone.insert(at);
      any = true;
    }
    return any;
  }

  // Adds to `gone` what an error on `line` of `text` is about. Of a line that
  // has mistakes, the returns of a default alone, which many types refuse, so
  // that the others get another build, or else all of them. A line with none is
  // where the compiler names the start of what is wrong: of its statement,
  // those that can change a type, or else all. With no mistake there either,
  // and `around`, those near the line.
  static void TakeOfLine(std::string_view text, int line, int around,
                         const std::vector<SwitchedMistake> &mistakes,
                         Places &gone) {
    auto covers = [&](const SwitchedMistake &one) {
      return one.first_line <= line && line <= one.last_line;
    };
    auto is_default = [&](const SwitchedMistake &one) {
      return covers(one) && one.kind == MistakeKind::kDefault;
    };
    if (Take(mistakes, gone, is_default) || Take(mistakes, gone, covers)) return;
    auto pieces = StatementAt(text, line);
    auto in_it = [&](const SwitchedMistake &one) {
      return absl::c_any_of(pieces, [&](const auto &piece) {
        return piece.first <= one.start && one.start < piece.second;
      });
    };
    auto changes_a_type = [&](const SwitchedMistake &one) {
      return in_it(one) && CanChangeAType(one);
    };
    if (Take(mistakes, gone, changes_a_type) || Take(mistakes, gone, in_it) ||
        around == 0) {
      return;
    }
    TakeNear(line, around, mistakes, gone);
  }

  static void TakeNear(int line, int around,
                       const std::vector<SwitchedMistake> &mistakes,
                       Places &gone) {
    Take(mistakes, gone, [&](const SwitchedMistake &one) {
      return one.first_line <= line + around && line - around <= one.last_line;
    });
  }

  // What the compiler says of a line.
  enum class Says { kError, kAtConstant, kInFunction, kNote };
  struct Said {
    std::string_view file;
    int line;
    Says says;
  };

  // What the compiler refuses in a file.
  struct Refused {
    absl::btree_set<int> lines;
    // Where a mistake is in a function that a constant needs. Such a function
    // can have none, but the compiler names only the first one that it meets.
    absl::btree_set<int> in_functions;
  };

  // Adds to `gone` the next mistake on either side of each of `lines`: the
  // compiler may name a use of what is gone.
  static void TakeNeighbours(const absl::btree_set<int> &lines,
                             const std::vector<SwitchedMistake> &mistakes,
                             Places &gone) {
    for (int line : lines) {
      auto behind = static_cast<size_t>(
          absl::c_find_if(
              mistakes,
              [&](const SwitchedMistake &one) { return one.first_line > line; }) -
          mistakes.begin());
      if (behind < mistakes.size()) gone.insert(behind);
      if (behind > 0) gone.insert(behind - 1);
    }
  }

  // Takes out of `mistakes`, those of `text`, what is `refused`, and returns it.
  // If that is nothing for every line, the neighbours.
  static std::vector<SwitchedMistake> DropRefused(
      std::string_view text, const Refused &refused, int around,
      std::vector<SwitchedMistake> &mistakes) {
    Places gone;
    for (int line : refused.lines) {
      TakeOfLine(text, line, around, mistakes, gone);
    }
    for (int line : refused.in_functions) {
      TakeNear(line, around, mistakes, gone);
    }
    if (gone.empty()) TakeNeighbours(refused.lines, mistakes, gone);
    std::vector<SwitchedMistake> taken;
    std::vector<SwitchedMistake> left;
    for (size_t at = 0; at < mistakes.size(); ++at) {
      (gone.contains(at) ? taken : left).push_back(mistakes[at]);
    }
    mistakes = std::move(left);
    return taken;
  }

  // The errors and notes of the compiler. If a constant needs a function with a
  // mistake, the error is at the constant, and a note behind it names the
  // mistake, maybe in another file.
  static std::vector<Said> ReadErrors(std::string_view output) {
    static const absl::NoDestructor<RE2> kError(
        R"((?m)^(?:\./)?([\w./-]+):(\d+):\d+: (?:fatal )?(error|note):)"
        R"((.* function 'IsPlanted_')?)");
    std::vector<Said> said;
    // The place of the error that the notes now belong to.
    std::optional<size_t> error;
    std::string_view file;
    std::string_view kind;
    std::string_view mistake;
    int line = 0;
    while (
        RE2::FindAndConsume(&output, *kError, &file, &line, &kind, &mistake)) {
      Says says = kind == "error" ? Says::kError : Says::kNote;
      if (!mistake.empty()) says = Says::kInFunction;
      if (says == Says::kInFunction && error) {
        said[*error].says = Says::kAtConstant;
      }
      if (says == Says::kError) error = said.size();
      said.push_back({.file = file, .line = line, .says = says});
    }
    return said;
  }

  // The lines of `path` that the compiler names in an error, or, if it has
  // none there, in a note: a note may only say where a candidate is. But none
  // does once a constant is refused, as its notes are of the switch then.
  static Refused ErrorLines(std::string_view output, std::string_view path) {
    std::vector<Said> said = ReadErrors(output);
    auto lines_of = [&](Says says) {
      absl::btree_set<int> lines;
      for (const Said &one : said) {
        if (one.file == path && one.says == says) lines.insert(one.line);
      }
      return lines;
    };
    Refused refused = {.lines = lines_of(Says::kError),
                       .in_functions = lines_of(Says::kInFunction)};
    bool has_constant = absl::c_any_of(
        said, [](const Said &one) { return one.says == Says::kInFunction; });
    if (refused.lines.empty() && !has_constant) {
      refused.lines = lines_of(Says::kNote);
    }
    return refused;
  }

  // Whether the run without a mistake of `user`, which has the number `last`,
  // is one to compare the others with. An error if nothing can be said of it.
  absl::Status SaysWithoutAMistake(const Runs &said, const std::string &user,
                                   int last, Kind kind) {
    // Without it, a case that did not run would look like one that fails.
    if (said.stopped.contains({user, last})) {
      return FailedPreconditionErrorBuilder()
             << "could not say: the run without a mistake of " << user
             << " did not come to its end, as a limit of time or memory "
                "stopped it, or it crashed; run it again";
    }
    if (!said.lost.contains({user, last})) return absl::OkStatus();
    if (kind == Kind::kProofs) {
      say_(absl::StrCat("not compared, as it does not end: ", user));
      return absl::OkStatus();
    }
    if (auto at = said.crashed.find(user); at != said.crashed.end()) {
      return FailedPreconditionErrorBuilder()
             << "could not say: " << user
             << " crashed with no mistake on: " << at->second;
    }
    return InternalErrorBuilder()
           << "the run without a mistake left no log of " << user;
  }

  // Runs the cases of `users` that `filter` names, or all, once for each of
  // `mistakes`, and once without one, which says which cases fail anyway.
  absl::StatusOr<Outcomes> RunAll(const Names &users,
                                  const std::vector<int> &mistakes, Kind kind,
                                  const std::string &filter = {}) {
    ASSIGN_OR_RETURN(auto said, Run(users, mistakes, kind, filter));
    int last = LastRun(mistakes);
    for (const std::string &user : users) {
      RETURN_IF_ERROR(SaysWithoutAMistake(said, user, last, kind));
    }
    Outcomes outcomes;
    // A copy, as to ask for a run that is lost adds to the results.
    CaseResults without = said.results[last];
    for (const auto &[test, result] : without) {
      if (result.failed) {
        say_(absl::StrCat("not compared, as it fails without a mistake: ",
                          test));
      }
    }
    for (size_t at = 0; at < mistakes.size(); ++at) {
      CaseResults &cases = said.results[static_cast<int>(at) + 1];
      absl::erase_if(cases, [&](const auto &each) {
        auto found = without.find(each.first);
        return found == without.end() || found->second.failed;
      });
      AddResults(mistakes[at], cases, outcomes.records);
    }
    // A case that no mistake let run is still one.
    for (const auto &[test, result] : without) {
      if (!result.failed) outcomes.records.try_emplace(test);
    }
    AddCutOff(said, mistakes, outcomes);
    return outcomes;
  }

  // Adds to `outcomes` which of their cases did not run in `said`, runs of
  // `mistakes`, as the program ended before them.
  static void AddCutOff(Runs &said, const std::vector<int> &mistakes,
                        Outcomes &outcomes) {
    for (const auto &[user, run] : said.stopped) {
      auto at = static_cast<size_t>(run) - 1;
      if (at >= mistakes.size() || said.hung.contains({user, run})) continue;
      const CaseResults &ran = said.results[run];
      for (const std::string &test : said.cases_of[user]) {
        if (ran.contains(test) || !outcomes.records.contains(test)) continue;
        outcomes.cut_off[{test, mistakes[at]}].insert(user);
      }
    }
  }

  // Bazel gives a test that it runs once no number.
  static int LastRun(const std::vector<int> &mistakes) {
    return std::max(static_cast<int>(mistakes.size()) + 1, 2);
  }

  // A limit of `seconds` and `more`, in whole seconds.
  static int GuardOf(double seconds, int more) {
    return more + static_cast<int>(std::ceil(seconds));
  }

  // Seconds after which a run is stopped.
  int LimitOf(const Names &users, Kind kind) const {
    if (kind == Kind::kProofs) return kProofSeconds;
    double longest = 0;
    for (const std::string &user : users) {
      longest = std::max(longest, seconds_of_.at(user));
    }
    return GuardOf(kRoom * longest, kMoreRunSeconds);
  }

  std::vector<std::string> CommandOf(const Batch &batch, Kind kind) const {
    const auto &[users, mistakes, filter] = batch;
    std::vector<std::string> command =
        Bazel({"test", "--noshow_progress", "--keep_going",
               "--test_output=summary", "--test_summary=none",
               "--copt=-ferror-limit=0", std::string(kNoChecks),
               // Also of the tests that pass, when another could not run.
               "--remote_download_regex=/test\\.log$",
               // A shard has its log elsewhere.
               "--test_sharding_strategy=disabled",
               // With a limit of its own, a run must not write to the shared
               // test cache; dircachefs's tools/bazel refuses it without this.
               "--nocache_test_results",
               absl::StrCat("--runs_per_test=", LastRun(mistakes)),
               absl::StrCat("--test_timeout=", LimitOf(users, kind))});
    // What the switches read (switched_mistakes.cc). Proofs take the list as
    // an argument (planted_proof_main.cc).
    command.push_back(absl::StrCat("--test_env=PLANTED_GUESTS=,",
                                   absl::StrJoin(guests_, ","), ","));
    // Without it, the number of the run is that of the mistake.
    if (mistakes.size() < static_cast<size_t>(planted_) ||
        absl::c_linear_search(mistakes, 0)) {
      std::string numbers =
          absl::StrCat(",", absl::StrJoin(mistakes, ","), ",");
      if (kind == Kind::kProofs) {
        command.push_back(
            absl::StrCat("--test_arg=--planted_numbers=", numbers));
      } else {
        command.push_back(absl::StrCat("--test_env=PLANTED_NUMBERS=", numbers));
      }
    }
    if (!filter.empty()) {
      command.push_back(absl::StrCat("--test_filter=", filter));
    }
    command.emplace_back("--");
    command.insert(command.end(), users.begin(), users.end());
    return command;
  }

  static bool EndedWell(const groundrules::CommandResult &result) {
    return result.exit_code == 0 || result.exit_code == kTestsFailed;
  }

  // The runs that left no log, by the output of Bazel.
  static absl::StatusOr<Runs> LostRuns(
      const groundrules::CommandResult &result) {
    // A machine of BuildBuddy may take a crash of the test for one of its own
    // and send no log. The log of an earlier run is then still there.
    // It is also there if the test did not build.
    // What follows a line that ends with a colon says why.
    static const absl::NoDestructor<RE2> kFailure(
        R"((?m)^ERROR: ([^\n]*) failed: ([^\n]*:\n[^\n]*|[^\n]*))");
    static const absl::NoDestructor<RE2> kNoLog(
        R"(Testing (\S+) \(run (\d+) of \d+\)$)");
    Runs all;
    bool did_run = true;
    std::string_view output = result.output;
    std::string_view what;
    std::string_view why;
    while (RE2::FindAndConsume(&output, *kFailure, &what, &why)) {
      std::string label;
      int number = 0;
      if (RE2::PartialMatch(what, *kNoLog, &label, &number)) {
        all.lost.emplace(label, number);
        all.failures.emplace(std::pair(label, number),
                             absl::StrReplaceAll(why, {{"\n", " "}}));
      } else {
        did_run = false;
      }
    }
    if (!did_run || (!EndedWell(result) && all.lost.empty())) {
      return InternalErrorBuilder()
             << "the tests did not run: " << result.output;
    }
    return all;
  }

  // The runs without a log are in the result, and the cases are not yet.
  absl::StatusOr<Runs> RunCommands(const Names &users,
                                   const std::vector<int> &mistakes, Kind kind,
                                   const std::string &filter) {
    // Apart, as one command has one limit for all its tests.
    std::array<Names, 2> parts;
    std::vector<Batch> open;
    for (const std::string &user : users) {
      parts[guests_.contains(user) ? 1 : 0].insert(user);
    }
    for (Names &part : parts) {
      if (part.empty()) continue;
      open.push_back(
          {.users = std::move(part), .mistakes = mistakes, .filter = filter});
    }
    Runs all;
    while (!open.empty()) {
      Batch batch = std::move(open.back());
      open.pop_back();
      ASSIGN_OR_RETURN(groundrules::CommandResult result,
                       runner_->Run(CommandOf(batch, kind)));
      ASSIGN_OR_RETURN(Runs of_batch, LostRuns(result));
      all.lost.insert(of_batch.lost.begin(), of_batch.lost.end());
      if (!EndedWell(result)) RunTheRest(of_batch, std::move(batch), all, open);
    }
    return all;
  }

  // Bazel stops at a run that BuildBuddy takes for a failure of a machine, and
  // does not say which others it left out: they have no log or an old one. So
  // all have to run again, without the mistake for the test that it crashed.
  static void RunTheRest(const Runs &stopped, Batch batch, Runs &all,
                         std::vector<Batch> &open) {
    // With no mistakes to choose from, both runs are of the same.
    if (batch.mistakes.empty()) return;
    int last = LastRun(batch.mistakes);
    absl::btree_map<std::string, std::vector<int>> alone;
    for (const auto &[user, run] : stopped.lost) {
      batch.users.erase(user);
      std::vector<int> &left =
          alone.try_emplace(user, batch.mistakes).first->second;
      auto at = static_cast<size_t>(run) - 1;
      if (at < left.size() && left[at] != 0) {
        left[at] = 0;
      } else {
        // It was no mistake that crashed it.
        all.lost.emplace(user, last);
        all.crashed.emplace(user, stopped.failures.at({user, run}));
      }
    }
    for (auto &[user, left] : alone) {
      if (!all.lost.contains({user, last})) {
        open.push_back({.users = {user},
                        .mistakes = std::move(left),
                        .filter = batch.filter});
      }
    }
    if (!batch.users.empty()) open.push_back(std::move(batch));
  }

  absl::StatusOr<Runs> Run(const Names &users, const std::vector<int> &mistakes,
                           Kind kind, const std::string &filter = {}) {
    int runs = LastRun(mistakes);
    ASSIGN_OR_RETURN(Runs all, RunCommands(users, mistakes, kind, filter));
    ASSIGN_OR_RETURN(std::string logs, Ask(Bazel({"info", "--noshow_progress",
                                                  "--ui_event_filters=-info",
                                                  "bazel-testlogs"})));
    // The last line, as a warning may come before it.
    std::vector<std::string> said =
        absl::StrSplit(logs, '\n', absl::SkipWhitespace());
    if (said.empty()) return InternalErrorBuilder() << "no bazel-testlogs";
    for (const std::string &user : users) {
      for (int run = 1; run <= runs; ++run) {
        if (all.lost.contains({user, run})) continue;
        RETURN_IF_ERROR(
            TakeLog(absl::StrCat(said.back(), "/", PathOf(user), "/run_", run,
                                 "_of_", runs, "/test.log"),
                    user, run, kind, all));
      }
    }
    if (kind == Kind::kProofs) TakeLostAsMissed(users, runs, all);
    for (const auto &[stopped, test] : all.hung) {
      guarded_.insert(absl::StrCat(test, " of ", stopped.first, " with ",
                                   WhatWasOn(mistakes, stopped.second)));
    }
    return all;
  }

  // The mistake that was on in the run `run` of a run of `mistakes`.
  std::string WhatWasOn(const std::vector<int> &mistakes, int run) const {
    // A run of no numbers is of the mistake that a commit names.
    if (mistakes.empty()) return named_now_;
    auto at = static_cast<size_t>(run) - 1;
    // The last run has none, and RunAll says of it in words of its own.
    if (at >= mistakes.size()) return "no mistake";
    return planted_names_[static_cast<size_t>(mistakes[at]) - 1];
  }

  // Takes into `all` what the log in `file` says of the run of `user`.
  absl::Status TakeLog(const std::string &file, const std::string &user,
                       int run, Kind kind, Runs &all) {
    absl::StatusOr<std::string> log = ReadFileToString(file);
    bool is_lost = absl::IsNotFound(log.status());
    if (!is_lost) {
      RETURN_IF_ERROR(log.status());
      is_lost = kind == Kind::kProofs && !HasEnd(*log);
    }
    if (is_lost) {
      all.lost.emplace(user, run);
      return absl::OkStatus();
    }
    bool is_guarded = kind == Kind::kTests && IsStoppedByGuard(user, *log);
    if (is_guarded || (kind == Kind::kTests && !CameToItsEnd(*log))) {
      all.stopped.emplace(user, run);
    }
    CaseResults cases;
    std::string ended_in = AddCaseResults(*log, cases);
    for (const auto &[name, result] : cases) {
      all.results[run][name].failed |= result.failed;
      all.cases_of[user].insert(name);
    }
    if (is_guarded) {
      // It says nothing of the case that it stopped.
      all.results[run].erase(ended_in);
      all.hung.emplace(std::pair(user, run), std::move(ended_in));
    }
    return absl::OkStatus();
  }

  // Whether a guard of the clock says that it stopped the run of `test`.
  bool IsStoppedByGuard(const std::string &test, std::string_view log) const {
    // What Bazel's test-setup.sh writes.
    return absl::StrContains(log, "-- Test timed out at ") ||
           (guests_.contains(test) && SaysHang(log));
  }

  // Whether the last that gtest said of its whole run or of a case is not that
  // one began.
  static bool CameToItsEnd(std::string_view log) {
    static const absl::NoDestructor<RE2> kLine(
        R"((?m)^(?:\x1b\[[\d;]*m)?\[(?: RUN +|==========)\](.*)$)");
    // A program without gtest says neither.
    std::string_view last = " ran.";
    std::string_view rest;
    while (RE2::FindAndConsume(&log, *kLine, &rest)) last = rest;
    return absl::StrContains(last, " ran.");
  }

  // Of a proof that was stopped, or that broke off, the case only begins.
  static bool HasEnd(std::string_view log) {
    static const absl::NoDestructor<RE2> kEnd(
        R"((?m)^\[ *(?:OK|FAILED) *\] Proof\.)");
    return RE2::PartialMatch(log, *kEnd);
  }

  // A mistake that hangs a unit test is caught. A proof may only take longer
  // with it and still hold. All runs but the last are with a mistake.
  void TakeLostAsMissed(const Names &proofs, int runs, Runs &all) const {
    for (const std::string &proof : proofs) {
      bool is_said = false;
      for (int run = 1; run < runs; ++run) {
        if (!all.lost.contains({proof, run})) continue;
        all.results[run][CaseOfProof(proof)] = {.failed = false};
        if (!std::exchange(is_said, true)) {
          say_(
              absl::StrCat("taken as not finding a mistake with which it does ",
                           "not end: ", proof));
        }
      }
    }
  }

  // A line that no run tried claims what nothing checks. It is refused if no
  // run could have tried it: its case is not among the `added` ones, or its
  // test uses no code. Else it is said, as another tree or machine may try it.
  void AddUntried(const Names &added, std::vector<Unproven> &unproven) {
    for (const NamedMistake &mistake : named_) {
      if (!tried_.insert(mistake.test).second) continue;
      std::string why;
      if (!added.contains(mistake.test)) {
        why =
            "no case of that name is new; fix: name a new case in the line, or "
            "leave the line out";
      } else if (auto at = without_code_.find(mistake.test);
                 at != without_code_.end()) {
        why = absl::StrCat(at->second,
                           " uses no code directly; fix: have the test use the "
                           "code of the line directly, or leave the line out");
      } else {
        say_(absl::StrCat(
            "not tried, as its case is not judged: the Catches line of ",
            mistake.test, " in ", mistake.file));
        continue;
      }
      unproven.push_back({.test = mistake.test, .untried = std::move(why)});
    }
  }

  // Takes out of what each case may repeat the checks that miss a mistake which
  // a commit names for it, if it catches that.
  absl::Status TryNamed(const Trial &trial, const Names &only_tried,
                        std::vector<Pending> &pending) {
    for (const NamedMistake &mistake : named_) {
      auto each = absl::c_find_if(pending, [&](const Pending &one) {
        return one.found.test == mistake.test;
      });
      if (each == pending.end()) continue;
      tried_.insert(mistake.test);
      RETURN_IF_ERROR(TryOne(trial, mistake,
                             only_tried.contains(mistake.test), *each));
    }
    return absl::OkStatus();
  }

  // An error if `mistake` is in a helper, which would show what its caller
  // does. Not if it is in a .bzl and changes what the test is given: what that
  // sets is the test's to test.
  absl::Status ExpectTested(const Trial &trial, const NamedMistake &mistake) {
    if (!IsTestonly(mistake.file) ||
        absl::c_any_of(trial.files, [&](const std::string &label) {
          return PathOf(label) == mistake.file;
        })) {
      return absl::OkStatus();
    }
    ASSIGN_OR_RETURN(bool is_given, ChangesTheArgs(trial.target, mistake));
    if (is_given) return absl::OkStatus();
    return InvalidArgumentErrorBuilder()
           << "a Catches line names a mistake in " << mistake.file << ", which "
           << trial.target << " does not test";
  }

  absl::StatusOr<bool> ChangesTheArgs(const std::string &test,
                                      const NamedMistake &mistake) {
    if (!absl::EndsWith(mistake.file, ".bzl")) return false;
    std::string path = InTree(mistake.file);
    ASSIGN_OR_RETURN(std::string text, ReadFileToString(path));
    ASSIGN_OR_RETURN(std::string with, WithNamedMistake(text, mistake));
    ASSIGN_OR_RETURN(std::string before, ArgsOf(test));
    RETURN_IF_ERROR(WriteStringToFile(path, with));
    absl::StatusOr<std::string> after = ArgsOf(test);
    RETURN_IF_ERROR(WriteStringToFile(path, text));
    RETURN_IF_ERROR(after.status());
    return before != *after;
  }

  // The args of `test`, as Bazel prints them of its rule.
  absl::StatusOr<std::string> ArgsOf(const std::string &test) {
    ASSIGN_OR_RETURN(
        std::string rule,
        Ask(Bazel({"query", "--noshow_progress", "--ui_event_filters=-info",
                   "--output=build", test})));
    static const absl::NoDestructor<RE2> kArgs(R"((?m)^ +args = (.*)$)");
    std::string args;
    RE2::PartialMatch(rule, *kArgs, &args);
    return args;
  }

  // Whether the line of `mistake` is true of the case of `pending`.
  absl::Status TryOne(const Trial &trial, const NamedMistake &mistake,
                      bool only_tried, Pending &pending) {
    // Of one that is alone already, or whose line alone is tried, only whether
    // the line is true counts:
    // what else fails with its mistake is nothing that it may repeat, and a
    // guard that stops a run of it hides nothing.
    bool was_alone = only_tried || IsAlone(pending, !trial.others.empty());
    if (was_alone && !pending.others) pending.others.emplace();
    RETURN_IF_ERROR(ExpectTested(trial, mistake));
    Holders holders;
    if (mistake.hangs) {
      ASSIGN_OR_RETURN(std::optional<Holders> found,
                       HoldersForAHang(trial, mistake, pending));
      if (!found) return absl::OkStatus();
      holders = *std::move(found);
    }
    std::string path = InTree(mistake.file);
    ASSIGN_OR_RETURN(std::string text, ReadFileToString(path));
    ASSIGN_OR_RETURN(std::string with, WithNamedMistake(text, mistake));
    RETURN_IF_ERROR(WriteStringToFile(path, with));
    named_now_ = absl::StrCat("the mistake that the Catches line of ",
                              mistake.test, " names in ", mistake.file);
    Names guarded = guarded_;
    absl::Status tried = TryBuilt(trial, mistake, holders, pending);
    if (was_alone) guarded_ = std::move(guarded);
    tried.Update(WriteStringToFile(path, text));
    return tried;
  }

  // Two runs of nothing but the case `test` of `targets`, with what the files
  // have now.
  absl::StatusOr<Runs> RunAlone(const Names &targets, const std::string &test) {
    // A guard that stops it here hides no catch of another.
    Names guarded = guarded_;
    absl::StatusOr<Runs> runs = Run(targets, {}, Kind::kTests, FilterOf(test));
    guarded_ = std::move(guarded);
    return runs;
  }

  // Whether `test` comes to its end and passes, alone and in both runs.
  absl::StatusOr<bool> PassesAlone(const std::string &target,
                                   const std::string &test) {
    ASSIGN_OR_RETURN(Runs runs, RunAlone({target}, test));
    return absl::c_all_of(std::array{1, 2}, [&](int run) {
      auto found = runs.results[run].find(test);
      return !runs.lost.contains({target, run}) &&
             !runs.stopped.contains({target, run}) &&
             found != runs.results[run].end() && !found->second.failed;
    });
  }

  // The first of `targets` in which a guard of the clock stops `test`, alone
  // and in both runs.
  absl::StatusOr<std::optional<std::string>> WhereItHangs(
      const std::vector<std::string> &targets, const std::string &test) {
    for (const std::string &target : targets) {
      ASSIGN_OR_RETURN(bool hangs, HangsAlone(target, test));
      if (hangs) return target;
    }
    return std::nullopt;
  }

  // Whether a guard of the clock stops `test`, alone and in both runs.
  absl::StatusOr<bool> HangsAlone(const std::string &target,
                                  const std::string &test) {
    ASSIGN_OR_RETURN(Runs runs, RunAlone({target}, test));
    return absl::c_all_of(std::array{1, 2}, [&](int run) {
      auto found = runs.hung.find({target, run});
      return found != runs.hung.end() && found->second == test;
    });
  }

  // The other tests of a trial that have a case.
  struct Holders {
    Names all;  // or that left no log, which would say so
    // Those in which it passes alone, in both runs.
    std::vector<std::string> passing;
  };

  // Those of `targets` that have the case `test`, with no mistake planted.
  absl::StatusOr<Holders> HoldersOf(const std::string &test,
                                    const Names &targets) {
    ASSIGN_OR_RETURN(Runs runs, RunAlone(targets, test));
    Holders holders;
    for (const std::string &target : targets) {
      if (runs.cases_of[target].contains(test) ||
          runs.lost.contains({target, 1}) || runs.lost.contains({target, 2})) {
        holders.all.insert(target);
      }
    }
    for (const std::string &target : holders.all) {
      ASSIGN_OR_RETURN(bool passes, PassesAlone(target, test));
      if (passes) holders.passing.push_back(target);
    }
    return holders;
  }

  // Those that hold the case, for a hang of it. No value if a hang would be no
  // catch, as the case does not pass alone without a mistake.
  absl::StatusOr<std::optional<Holders>> HoldersForAHang(
      const Trial &trial, const NamedMistake &mistake, Pending &pending) {
    ASSIGN_OR_RETURN(bool passes, PassesAlone(trial.target, mistake.test));
    if (passes) {
      ASSIGN_OR_RETURN(Holders holders,
                       HoldersOf(mistake.test, trial.others));
      return std::optional<Holders>(std::move(holders));
    }
    say_(absl::StrCat("a hang of ", mistake.test, " would be no catch, as it ",
                      "does not pass alone, in both runs, without a mistake"));
    // Another test may run one that this one does not.
    if (!pending.unseen) {
      pending.found.untrue =
          "does not pass alone without a mistake, so that the hang that its "
          "Catches line names would be no catch";
    }
    return std::nullopt;
  }

  // Runs all tests of `trial` with the mistake that is planted now. Not the
  // case of `mistake` if that hangs, as it would hide those after it, in any
  // test that has it.
  absl::StatusOr<Runs> RunWithNamed(const Trial &trial,
                                    const NamedMistake &mistake) {
    Names users = trial.others;
    users.insert(trial.target);
    std::string filter;
    if (mistake.hangs) filter = absl::StrCat("-", FilterOf(mistake.test));
    return Run(users, {}, Kind::kTests, filter);
  }

  // Runs the case of `pending`, unless that `hangs`, and those that may repeat
  // it again, where `runs` did not come to them as a case before them ended the
  // program. Adds what they do to `cases`, and what hangs to `runs`.
  absl::Status RunCutOffWithNamed(const Pending &pending, bool hangs,
                                  Runs &runs, CaseResults &cases) {
    Names left;
    for (const auto &names : {pending.own, pending.others}) {
      if (names) left.insert(names->begin(), names->end());
    }
    if (!hangs) left.insert(pending.found.test);
    Names users;
    for (const auto &stopped : runs.stopped) {
      if (!runs.hung.contains(stopped)) users.insert(stopped.first);
    }
    while (!users.empty()) {
      absl::erase_if(
          left, [&](const std::string &test) { return cases.contains(test); });
      if (left.empty()) break;
      RETURN_IF_ERROR(RunSomeWithNamed(users, left, runs, cases));
    }
    return absl::OkStatus();
  }

  // Runs the first of `left` in `users` with the mistake that is planted now.
  // Takes them out of `left` if none of them has a result.
  absl::Status RunSomeWithNamed(const Names &users, Names &left, Runs &runs,
                                CaseResults &cases) {
    Names tests = FirstThatFit(left, users);
    say_(absl::StrCat(
        "run again with ", named_now_,
        ", as the program ended before them: ", absl::StrJoin(tests, ", ")));
    ASSIGN_OR_RETURN(Runs again,
                     Run(users, {}, Kind::kTests, FilterOfAll(tests)));
    size_t ran = cases.size();
    cases.merge(again.results[1]);
    cases.merge(again.results[2]);
    runs.hung.merge(again.hung);
    if (cases.size() == ran) {
      for (const std::string &test : tests) left.erase(test);
    }
    return absl::OkStatus();
  }

  // Whether the case of `mistake`, which is planted now, hangs in the test of
  // `trial` or in one of `holders`, and says so.
  absl::StatusOr<bool> IsCaughtByAHang(const Trial &trial,
                                       const NamedMistake &mistake,
                                       const Holders &holders) {
    const std::string &test = mistake.test;
    // One kernel alone may have what the case is about.
    std::vector<std::string> targets = holders.passing;
    targets.insert(targets.begin(), trial.target);
    ASSIGN_OR_RETURN(std::optional<std::string> where,
                     WhereItHangs(targets, test));
    if (!where) {
      say_(absl::StrCat(test, " does not hang, alone and in both runs, with ",
                        "the mistake that its Catches line names in ",
                        mistake.file));
      return false;
    }
    std::string elsewhere =
        *where == trial.target ? "" : absl::StrCat(", in ", *where);
    say_(absl::StrCat("caught by a hang: the mistake that the Catches line ",
                      "of ", test, " names in ", mistake.file, elsewhere));
    if (!holders.all.empty()) {
      say_(absl::StrCat("with that mistake, ", test, " is left out of these ",
                        "too, which have it or left no log: ",
                        absl::StrJoin(holders.all, ", ")));
    }
    return true;
  }

  // Whether the case of `pending` failed with the mistake, by the `cases` that
  // `runs` of `trial` have with it. Says, and notes in `pending`, that it did
  // not. An error if the mistake kept it from running. A hang, which a caller
  // has seen already, is shown.
  absl::StatusOr<bool> IsShown(const Trial &trial, const NamedMistake &mistake,
                               const Runs &runs, const CaseResults &cases,
                               Pending &pending) {
    if (mistake.hangs) return true;
    const std::string &test = pending.found.test;
    auto own = cases.find(test);
    if (own == cases.end()) {
      std::string what = absl::StrCat(
          test, " did not run in ", trial.target,
          " with the mistake that its Catches line names in ", mistake.file);
      // It runs there without one, so something kept it from running.
      if (!pending.unseen) {
        return FailedPreconditionErrorBuilder()
               << "could not say, as "
               << (runs.hung.empty() ? "" : "a hang guard stopped runs: ")
               << what;
      }
      say_(what);
      return false;
    }
    if (own->second.failed) return true;
    std::string how = absl::StrCat(
        "does not fail with the mistake that its Catches line names in ",
        mistake.file);
    say_(absl::StrCat(test, " ", how));
    pending.found.untrue = std::move(how);
    return false;
  }

  // Tries `mistake`, which is planted now, if the tests build with it. One that
  // does not compile is a finding of the line that names it.
  absl::Status TryBuilt(const Trial &trial, const NamedMistake &mistake,
                        const Holders &holders, Pending &pending) {
    Names users = trial.others;
    users.insert(trial.target);
    std::vector<std::string> command =
        Bazel({"build", "--noshow_progress", "--keep_going", "--color=no",
               std::string(kNoChecks), "--"});
    command.insert(command.end(), users.begin(), users.end());
    ASSIGN_OR_RETURN(groundrules::CommandResult result, runner_->Run(command));
    static const absl::NoDestructor<RE2> kError(
        R"((?m)^((?:\./)?[\w./-]+:\d+:\d+: (?:fatal )?error: .*)$)");
    std::string error;
    // A build that fails without one is said by the run of the tests.
    if (result.exit_code != 0 &&
        RE2::PartialMatch(result.output, *kError, &error)) {
      pending.found.does_not_compile = true;
      pending.found.untrue = std::move(error);
      return absl::OkStatus();
    }
    return TryPlanted(trial, mistake, holders, pending);
  }

  // `holders` have its case too, if that hangs.
  absl::Status TryPlanted(const Trial &trial, const NamedMistake &mistake,
                          const Holders &holders, Pending &pending) {
    const std::string &test = pending.found.test;
    if (mistake.hangs) {
      ASSIGN_OR_RETURN(bool caught, IsCaughtByAHang(trial, mistake, holders));
      if (!caught) {
        if (!pending.unseen) {
          pending.found.untrue = absl::StrCat(
              "does not hang with the mistake that its Catches line names in ",
              mistake.file);
        }
        return absl::OkStatus();
      }
    }
    // Both have the mistake.
    ASSIGN_OR_RETURN(Runs runs, RunWithNamed(trial, mistake));
    CaseResults cases = std::move(runs.results[1]);
    cases.merge(runs.results[2]);
    if (runs.lost.contains({trial.target, 1}) &&
        runs.lost.contains({trial.target, 2})) {
      return InternalErrorBuilder()
             << "the mistake that the Catches line of " << test
             << " names left no log of " << trial.target;
    }
    RETURN_IF_ERROR(RunCutOffWithNamed(pending, mistake.hangs, runs, cases));
    ASSIGN_OR_RETURN(bool is_shown,
                     IsShown(trial, mistake, runs, cases, pending));
    if (!is_shown) return absl::OkStatus();
    Names same_proofs;
    absl::c_copy_if(trial.proofs, std::inserter(same_proofs, same_proofs.end()),
                    [&](const std::string &proof) {
                      return pending.proofs &&
                             pending.proofs->contains(CaseOfProof(proof));
                    });
    if (!same_proofs.empty()) {
      ASSIGN_OR_RETURN(Runs of_proofs, Run(same_proofs, {}, Kind::kProofs));
      // Both have the mistake here too.
      cases.merge(of_proofs.results[1]);
    }
    pending.unseen = false;
    if (!pending.others && !runs.hung.empty()) {
      // LeaveWhatFails would not know of a case that a hang hides.
      return FailedPreconditionErrorBuilder()
             << "could not say, as a hang guard stopped "
             << runs.hung.begin()->second << " of "
             << runs.hung.begin()->first.first
             << " with the mistake that the Catches line of " << test
             << " names, which it may catch too";
    }
    LeaveWhatFails(cases, pending);
    return absl::OkStatus();
  }

  // Takes out of `pending` the checks that pass with a mistake that it catches.
  static void LeaveWhatFails(const CaseResults &cases, Pending &pending) {
    if (!pending.others) {
      pending.others.emplace();
      for (const auto &[name, result] : cases) {
        if (name != pending.found.test) pending.others->insert(name);
      }
    }
    // One that did not run may catch it too.
    for (std::optional<Names> *absl_nonnull names :
         {&pending.own, &pending.others, &pending.proofs}) {
      if (!*names) continue;
      absl::erase_if(**names, [&](const std::string &other) {
        auto found = cases.find(other);
        return found != cases.end() && !found->second.failed;
      });
    }
  }

  groundrules::CommandRunner *absl_nonnull runner_;
  const NewTestsOptions *absl_nonnull options_;
  absl::FunctionRef<void(std::string_view)> say_;
  std::vector<std::string> *absl_nonnull unjudged_;
  std::string base_;
  Names changed_;
  ChangedLines added_;
  std::string judged_file_;  // the test file whose cases are judged now
  // The line of each case, by its test file and name.
  absl::btree_map<std::pair<std::string, std::string>, int> case_lines_;
  // The files that each commit of the range changes.
  std::vector<Names> commits_;
  // ChangedOnlyElsewhere() of the test file that is judged.
  Names elsewhere_;
  Names tests_;  // all of the project
  // How the tests ended that ran as they are, by Bazel.
  absl::btree_map<std::string, std::string> statuses_;
  bool is_part_said_ = false;
  std::vector<NamedMistake> named_;
  // The cases whose line was tried.
  Names tried_;
  // By file, the cases not judged for repeats, whose line is tried.
  absl::btree_map<std::string, Names> only_tried_;
  // The new cases of other modules in the tree.
  Names ignored_cases_;
  // By case that is not judged, its test that uses no code directly.
  absl::btree_map<std::string, std::string> without_code_;
  // The cases that a line of a commit pins to a function of the kernel.
  Names pinned_;
  int cpu_seconds_ = 0;  // that a program may work for
  absl::btree_map<std::string, double> seconds_of_;  // that a test took
  int planted_ = 0;                                  // in the last build
  // The files of the trial's helpers, and of the last build the numbers of the
  // mistakes that count against a pin.
  Names excused_;
  absl::btree_set<int> counted_;
  Names guests_;  // of the tests that are compared, those that run in one
  // The mistakes of the last build, by their numbers from 1: where each is and
  // what it does.
  std::vector<std::string> planted_names_;
  // What is on in a run of no numbers, if a commit names it.
  std::string named_now_;
  // The case, the test and the mistake of each run of the trial that is judged
  // that a guard of the clock stopped.
  Names guarded_;
};

}  // namespace

absl::StatusOr<std::vector<Unproven>> FindUnproven(
    groundrules::CommandRunner &runner, const NewTestsOptions &options,
    absl::FunctionRef<void(std::string_view)> say,
    std::vector<std::string> *absl_nonnull unjudged) {
  return Range(runner, options, say, unjudged).Judge();
}

}  // namespace bedrock
