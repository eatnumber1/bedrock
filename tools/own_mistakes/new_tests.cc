// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/own_mistakes/new_tests.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/no_destructor.h"
#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/functional/function_ref.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/status.h"
#include "bedrock/whole_file.h"
#include "checks/test_cases.h"
#include "re2/re2.h"
#include "tools/coverage/diff_coverage.h"
#include "tools/own_mistakes/case_outcomes.h"
#include "tools/own_mistakes/catches_lines.h"
#include "tools/own_mistakes/switched_mistakes.h"
#include "weakens/command_runner.h"

namespace bedrock {
namespace {

using Names = absl::btree_set<std::string>;

// chosen: a run of a small test takes a second on BuildBuddy, and 64 at once.
constexpr size_t kMostMistakes = 400;
// chosen: before a case is refused, the mistakes that did not fit in one build
// are tried too, in up to three more.
constexpr size_t kMostParts = 4;
// chosen: of all runs for a test file together, 2 minutes with 64 at once, and
// if a range changes more than five such files, 10 minutes for them all.
constexpr double kMostSeconds = 7680;
constexpr size_t kFilesWithAll = 5;
// chosen: a small unit test takes less on a busy machine too.
constexpr double kQuickSeconds = 5;
// chosen: with fewer, a new case may well catch none.
constexpr size_t kFewMistakes = 64;
// chosen: the tests that a new one is compared with, and those in guests, which
// take 3 to 60 seconds.
constexpr size_t kMostTests = 10;
constexpr size_t kMostGuestTests = 4;
// chosen: more than one leaves out the lines that the first errors hid.
constexpr int kMostBuilds = 8;
// chosen: most that does not compile is gone after two. Each build after these
// leaves out the mistakes around an error, twice as far as the one before.
constexpr int kExactBuilds = 3;

bool IsTestFile(std::string_view path) {
  return absl::EndsWith(path, "_test.cc");
}

// Whether `path` is code that a test tests, and no helper of one.
bool IsProductFile(std::string_view path) {
  return (absl::EndsWith(path, ".cc") || absl::EndsWith(path, ".h")) &&
         !IsTestFile(path) && !absl::StrContains(path, "testonly") &&
         !absl::StrContains(path, "test_helper");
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

// The names of the cases in `code`.
Names CasesOf(std::string_view code) {
  Names names;
  for (const groundrules::TestCase &test : groundrules::ReadTestCases(code)) {
    names.insert(absl::StrCat(test.suite, ".", test.name));
  }
  return names;
}

// One case, and the unit test it is in.
struct NewCase {
  std::string test;
  std::string file;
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
  // The unit tests that a run has no log of, with its number.
  absl::btree_set<std::pair<std::string, int>> lost;
};

class Range {
 public:
  Range(groundrules::CommandRunner &runner, const NewTestsOptions &options,
        absl::FunctionRef<void(std::string_view)> say)
      : runner_(&runner), options_(&options), say_(say) {}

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
    for (const NamedMistake &mistake : named_) {
      // In a test, it would show what that test expects and nothing else.
      if (!IsProductFile(mistake.file)) {
        return InvalidArgumentErrorBuilder()
               << "a Catches line names a mistake in " << mistake.file
               << ", which is not code that a test tests";
      }
    }
    ASSIGN_OR_RETURN(std::vector<NewCase> cases, NewCases());
    absl::btree_map<std::string, std::vector<std::string>> by_file;
    for (NewCase &each : cases) {
      by_file[each.file].push_back(std::move(each.test));
    }
    std::vector<Unproven> unproven;
    if (by_file.empty()) return unproven;
    ASSIGN_OR_RETURN(std::string diff, Ask({"git", "diff", "--unified=0",
                                            "--no-renames", base_, "HEAD"}));
    ASSIGN_OR_RETURN(added_, ParseChangedLines(diff));
    ASSIGN_OR_RETURN(tests_, Query("tests(//...)"));
    most_seconds_ =
        kMostSeconds * kFilesWithAll /
        static_cast<double>(std::max(by_file.size(), kFilesWithAll));
    for (const auto &[file, tests] : by_file) {
      RETURN_IF_ERROR(JudgeFile(file, tests, unproven));
    }
    return unproven;
  }

 private:
  // What a program prints, which must end well.
  absl::StatusOr<std::string> Ask(const std::vector<std::string> &command) {
    ASSIGN_OR_RETURN(groundrules::CommandResult result, runner_->Run(command));
    if (result.exit_code != 0) {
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

  // The cases that the head has and the base has not, by their names: one that
  // moved to another file is not new. Not those of a file that has lost as many
  // or more, which may be their old names, or cases that were merged.
  absl::StatusOr<std::vector<NewCase>> NewCases() {
    Names old;
    Names now;
    struct File {
      Names old;
      Names now;
    };
    absl::btree_map<std::string, File> files;
    for (const std::string &path : changed_) {
      if (!IsTestFile(path)) continue;
      File &file = files[path];
      std::vector<std::string> show = {"git", "show",
                                       absl::StrCat(base_, ":", path)};
      ASSIGN_OR_RETURN(groundrules::CommandResult before, runner_->Run(show));
      // A file that is new has no text there.
      if (before.exit_code == 0) file.old = CasesOf(before.output);
      absl::StatusOr<std::string> after = ReadFileToString(InTree(path));
      // Nor has one that is gone here.
      if (!absl::IsNotFound(after.status())) {
        RETURN_IF_ERROR(after.status());
        file.now = CasesOf(*after);
      }
      old.insert(file.old.begin(), file.old.end());
      now.insert(file.now.begin(), file.now.end());
    }
    std::vector<NewCase> cases;
    for (auto &[path, file] : files) {
      absl::erase_if(file.now, [&](const std::string &test) {
        return old.contains(test) || absl::StrContains(test, ".DISABLED_");
      });
      absl::erase_if(file.old, [&](const std::string &test) {
        return now.contains(test);
      });
      if (file.now.empty()) continue;
      if (file.old.size() >= file.now.size()) {
        say_(absl::StrCat("not judged, as ", file.old.size(),
                          " other cases are gone: ", path));
        continue;
      }
      for (const std::string &test : file.now) {
        cases.push_back({.test = test, .file = path});
      }
    }
    return cases;
  }

  // The files of code among `expression`.
  absl::StatusOr<Names> CodeIn(std::string_view expression) {
    ASSIGN_OR_RETURN(Names files,
                     Query(absl::StrCat("kind('source file', ", expression,
                                        ") intersect //...:*")));
    absl::erase_if(
        files, [](const std::string &label) { return !IsProductFile(label); });
    return files;
  }

  Names Changed(Names files) const {
    absl::erase_if(files, [&](const std::string &label) {
      return !changed_.contains(PathOf(label));
    });
    return files;
  }

  // The files that the unit test tests: of those that it uses directly, the
  // ones that the range changes. If it changes none, those of the programs that
  // the guest has, such as a daemon. If it changes none of them, those that are
  // used directly and have the name of the test, or all.
  absl::StatusOr<Names> ProductFiles(const std::string &program,
                                     const std::string &target) {
    ASSIGN_OR_RETURN(Names files,
                     CodeIn(absl::StrCat("deps(", program, ", 2)")));
    if (Names changed = Changed(files); !changed.empty()) return changed;
    if (RunsInAGuest(program)) {
      ASSIGN_OR_RETURN(Names all, CodeIn(absl::StrCat("deps(", target, ")")));
      // Not the harness.
      absl::erase_if(all, [](std::string_view label) {
        return absl::StartsWith(label, "//test/");
      });
      if (Names changed = Changed(all); !changed.empty()) return changed;
    }
    Names namesakes;
    for (const std::string &label : files) {
      std::string_view stem = label;
      stem = stem.substr(stem.rfind(':'));
      stem = stem.substr(0, stem.rfind('.'));
      if (absl::EndsWith(target, absl::StrCat(stem, "_test"))) {
        namesakes.insert(label);
      }
    }
    return namesakes.empty() ? files : namesakes;
  }

  // `target` and the next few unit tests that use one of `files` directly, and
  // none that reads the source, such as a lint. Without `target`, if it does
  // not run in this build.
  absl::StatusOr<Names> TestsOf(const Names &files, const std::string &target) {
    ASSIGN_OR_RETURN(
        Names programs,
        Query(ProgramsIn(absl::StrCat("rdeps(//..., kind('cc_library', "
                                      "same_pkg_direct_rdeps(",
                                      SetOf(files), ")), 1)"))));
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
      if (test == target || !tests_.contains(test)) continue;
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

  // Takes out of `users` those that do not pass as they are, or not in this
  // build, and the slowest until the rest can try kFewMistakes in the time that
  // there is. Says how many they can try.
  absl::StatusOr<size_t> KeepWhatThereIsTimeFor(const std::string &target,
                                                Names &users) {
    std::vector<std::string> command =
        Bazel({"test", "--noshow_progress", "--keep_going", "--color=no",
               "--test_output=summary", "--test_summary=short",
               "--skip_incompatible_explicit_targets",
               "--test_sharding_strategy=disabled", "--"});
    command.insert(command.end(), users.begin(), users.end());
    ASSIGN_OR_RETURN(groundrules::CommandResult result, runner_->Run(command));
    // Bazel's words for: one does not build, one fails, there is none.
    if (!absl::c_linear_search(std::array{0, 1, 3, 4}, result.exit_code)) {
      return InternalErrorBuilder()
             << "cannot run the tests: " << result.output;
    }
    for (const std::string &user : users) {
      if (!absl::StrContains(absl::StrCat("\n", result.output),
                             absl::StrCat("\n", user, " "))) {
        return InternalErrorBuilder()
               << "Bazel says nothing of " << user << ": " << result.output;
      }
    }
    static const absl::NoDestructor<RE2> kPassed(
        R"((?m)^(//\S+) +(?:\(cached\) )?PASSED in ([\d.]+)s)");
    std::string_view output = result.output;
    std::string test;
    double seconds = 0;
    std::vector<std::pair<double, std::string>> costs;
    absl::btree_map<std::string, double> seconds_of;
    double sum = 0;
    while (RE2::FindAndConsume(&output, *kPassed, &test, &seconds)) {
      // Steps, as a time that differs a little must not change the number of
      // mistakes. chosen: a second is about what a machine needs besides.
      double cost = seconds < kQuickSeconds
                        ? 1
                        : std::bit_ceil(static_cast<unsigned>(seconds) + 1);
      costs.emplace_back(test == target ? 0 : cost, test);
      sum += cost;
      seconds_of[test] = seconds;
    }
    absl::c_sort(costs);
    while (costs.size() > 1 && sum * kFewMistakes > most_seconds_) {
      say_(absl::StrCat("not compared, as it takes too long: ",
                        costs.back().second));
      sum -= costs.back().first;
      costs.pop_back();
    }
    users.clear();
    double longest = 0;
    for (const auto &[cost, user] : costs) {
      users.insert(user);
      longest = std::max(longest, seconds_of[user]);
    }
    // chosen: twice, as other machines are slower, and 5 for a quick test.
    cpu_seconds_ = 5 + static_cast<int>(std::ceil(2 * longest));
    // Mostly the same number, also when the machines are slower.
    return std::bit_floor(
        static_cast<size_t>(most_seconds_ / std::max(sum, 1.0)));
  }

  absl::Status JudgeFile(const std::string &file,
                         const std::vector<std::string> &tests,
                         std::vector<Unproven> &unproven) {
    ASSIGN_OR_RETURN(
        Names programs,
        Query(ProgramsIn(absl::StrCat("same_pkg_direct_rdeps(", file, ")"))));
    auto program = absl::c_find_if(programs, [&](const std::string &each) {
      return tests_.contains(TestOf(each));
    });
    if (program == programs.end()) {
      say_(absl::StrCat("not judged, as no unit test has it: ", file));
      return absl::OkStatus();
    }
    std::string target = TestOf(*program);
    ASSIGN_OR_RETURN(Names files, ProductFiles(*program, target));
    if (files.empty()) {
      say_(absl::StrCat("not judged, as it uses no code directly: ", target));
      return absl::OkStatus();
    }
    guests_.clear();
    if (RunsInAGuest(*program)) guests_.insert(target);
    ASSIGN_OR_RETURN(Names users, TestsOf(files, target));
    ASSIGN_OR_RETURN(size_t most, KeepWhatThereIsTimeFor(target, users));
    if (!users.contains(target)) {
      say_(absl::StrCat("not judged, as it does not pass here: ", target));
      return absl::OkStatus();
    }
    if (most < kFewMistakes) {
      say_(absl::StrCat("not judged, as it takes too long: ", target));
      return absl::OkStatus();
    }
    say_(absl::StrCat(target, ": ", tests.size(), " new cases, beside ",
                      users.size() - 1, " other tests of ",
                      absl::StrJoin(files, " ")));
    ASSIGN_OR_RETURN(PlantedFiles planted, MistakesOf(files));
    std::vector<Unproven> left;
    left.reserve(tests.size());
    for (const std::string &test : tests) {
      left.emplace_back();
      left.back().test = test;
      left.back().target = target;
    }
    bool is_first = true;
    for (const PlantedFiles &part :
         Parts(planted, std::min(most, kMostMistakes))) {
      if (left.empty()) break;
      ASSIGN_OR_RETURN(CaseRecords records, PlantAll(part, users));
      std::vector<Unproven> still;
      for (Unproven &each : left) {
        if (!records.contains(each.test)) {
          say_(absl::StrCat("not judged, as it does not pass: ", each.test));
          continue;
        }
        std::vector<std::string> others = MayRepeat(records, each.test);
        if (is_first) {
          RETURN_IF_ERROR(TryNamed(each.test, target, users, others));
          each.others = std::move(others);
        } else {
          std::erase_if(each.others, [&](const std::string &other) {
            return !absl::c_linear_search(others, other);
          });
        }
        each.caught += static_cast<int>(records[each.test].caught.size());
        each.planted += planted_;
        if (!each.others.empty()) still.push_back(std::move(each));
      }
      left = std::move(still);
      is_first = false;
    }
    absl::c_move(left, std::back_inserter(unproven));
    return absl::OkStatus();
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

  // The mistakes of `all` in parts of up to `most`, at least one: those on
  // lines that the range adds first, and then such that each part is of all the
  // code. No more than kMostParts, so some mistakes may be in none.
  std::vector<PlantedFiles> Parts(const PlantedFiles &all, size_t most) const {
    std::vector<std::pair<std::string, const SwitchedMistake *>> added;
    std::vector<std::pair<std::string, const SwitchedMistake *>> others;
    for (const auto &[path, file] : all) {
      absl::btree_set<int> lines;
      if (auto found = added_.find(path); found != added_.end()) {
        for (const ChangedLine &line : found->second) lines.insert(line.number);
      }
      for (const SwitchedMistake &mistake : file.mistakes) {
        auto line = lines.lower_bound(mistake.first_line);
        bool is_added = line != lines.end() && *line <= mistake.last_line;
        (is_added ? added : others).emplace_back(path, &mistake);
      }
    }
    size_t count = added.size() + others.size();
    size_t step = count / most + 1;
    for (size_t start = 0; start < step; ++start) {
      for (size_t at = start; at < others.size(); at += step) {
        added.push_back(others[at]);
      }
    }
    std::vector<PlantedFiles> parts(
        std::clamp<size_t>((count + most - 1) / most, 1, kMostParts), all);
    for (PlantedFiles &part : parts) {
      for (auto &[path, file] : part) file.mistakes.clear();
    }
    for (size_t at = 0; at < std::min(count, parts.size() * most); ++at) {
      const auto &[path, mistake] = added[at];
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

  // Plants the mistakes of `planted` and says what each case of `users` did
  // with each.
  absl::StatusOr<CaseRecords> PlantAll(PlantedFiles planted,
                                       const Names &users) {
    absl::StatusOr<CaseRecords> records = RunPlanted(planted, users);
    // What comes next would judge the mistakes of a file that keeps them.
    absl::Status restored;
    for (const auto &[path, file] : planted) {
      restored.Update(WriteStringToFile(InTree(path), file.text));
    }
    RETURN_IF_ERROR(restored);
    return records;
  }

  // Leaves the mistakes in the files.
  absl::StatusOr<CaseRecords> RunPlanted(PlantedFiles &planted,
                                         const Names &users) {
    for (int build = 0; build < kMostBuilds; ++build) {
      planted_ = 0;
      for (auto &[path, file] : planted) {
        for (SwitchedMistake &mistake : file.mistakes) {
          mistake.number = ++planted_;
        }
        RETURN_IF_ERROR(WriteStringToFile(
            InTree(path),
            WithSwitches(file.text, file.mistakes, cpu_seconds_)));
      }
      std::vector<std::string> command =
          Bazel({"build", "--noshow_progress", "--keep_going", "--color=no",
                 // Every error at once, and none of a planted condition.
                 "--copt=-ferror-limit=0", "--"});
      command.insert(command.end(), users.begin(), users.end());
      ASSIGN_OR_RETURN(groundrules::CommandResult result,
                       runner_->Run(command));
      if (result.exit_code == 0) return RunAll(users);
      size_t dropped = 0;
      for (auto &[path, file] : planted) {
        dropped +=
            DropRefused(ErrorLines(result.output, path),
                        build < kExactBuilds ? 0 : 1 << build, file.mistakes);
      }
      if (dropped == 0) {
        return InternalErrorBuilder()
               << "does not build with the mistakes: " << result.output;
      }
      say_(absl::StrCat("left out, as they do not compile: ", dropped));
    }
    return InternalErrorBuilder()
           << "still does not build after " << kMostBuilds << " tries";
  }

  // Takes out the mistakes up to `around` lines from one of `lines`: at first,
  // on each line that has one, the returns of a default alone, which many types
  // refuse, so that the others get another build. If there is none, the next
  // one on either side goes: the compiler may name the start of what a mistake
  // is in, or a use of what is gone.
  static size_t DropRefused(const absl::btree_set<int> &lines, int around,
                            std::vector<SwitchedMistake> &mistakes) {
    size_t before = mistakes.size();
    for (int line : lines) {
      auto is_there = [&](const SwitchedMistake &mistake) {
        return mistake.first_line <= line + around &&
               line - around <= mistake.last_line;
      };
      size_t defaults = 0;
      if (around == 0) {
        defaults = std::erase_if(mistakes, [&](const SwitchedMistake &mistake) {
          return is_there(mistake) && mistake.kind == MistakeKind::kDefault;
        });
      }
      if (defaults == 0) std::erase_if(mistakes, is_there);
    }
    if (mistakes.size() != before) return before - mistakes.size();
    for (int line : lines) {
      auto behind = absl::c_find_if(mistakes, [&](const SwitchedMistake &one) {
        return one.first_line > line;
      });
      if (behind != mistakes.end()) behind = mistakes.erase(behind);
      if (behind != mistakes.begin()) mistakes.erase(std::prev(behind));
    }
    return before - mistakes.size();
  }

  // The lines of `path` that the compiler names.
  static absl::btree_set<int> ErrorLines(std::string_view output,
                                         std::string_view path) {
    static const absl::NoDestructor<RE2> kError(
        R"((?m)^(?:\./)?([\w./-]+):(\d+):\d+: (?:fatal )?(?:error|note):)");
    absl::btree_set<int> lines;
    std::string_view file;
    int line = 0;
    while (RE2::FindAndConsume(&output, *kError, &file, &line)) {
      if (file == path) lines.insert(line);
    }
    return lines;
  }

  // Runs the tests once for each mistake, by the number of the run. The last
  // run has no mistake, and says which cases fail anyway.
  absl::StatusOr<CaseRecords> RunAll(const Names &users) {
    // Bazel gives a test that it runs once no number.
    int runs = std::max(planted_ + 1, 2);
    ASSIGN_OR_RETURN(auto said, Run(users, runs));
    auto &[results, lost] = said;
    for (const std::string &user : users) {
      if (lost.contains({user, runs})) {
        return InternalErrorBuilder()
               << "the run without a mistake left no log of " << user;
      }
    }
    CaseRecords records;
    const CaseResults &without = results[runs];
    for (const auto &[test, result] : without) {
      if (result.failed) {
        say_(absl::StrCat("not compared, as it fails without a mistake: ",
                          test));
      }
    }
    for (auto &[run, cases] : results) {
      if (run == runs) continue;
      absl::erase_if(cases, [&](const auto &each) {
        auto found = without.find(each.first);
        return found == without.end() || found->second.failed;
      });
      AddResults(run, cases, records);
    }
    // A case that no mistake let run is still one.
    for (const auto &[test, result] : without) {
      if (!result.failed) records.try_emplace(test);
    }
    say_(absl::StrCat("mistakes planted: ", planted_));
    return records;
  }

  absl::StatusOr<Runs> Run(const Names &users, int runs) {
    std::vector<std::string> command = Bazel(
        {"test", "--noshow_progress", "--keep_going", "--test_output=summary",
         "--test_summary=none", "--copt=-ferror-limit=0",
         // Also of the tests that pass, when another could not run.
         "--remote_download_regex=/test\\.log$",
         // A shard has its log elsewhere.
         "--test_sharding_strategy=disabled",
         absl::StrCat("--runs_per_test=", runs)});
    // chosen: a mistake can make a test wait for ever, and a unit test takes
    // less than a second. A guest has a limit of its own.
    if (guests_.empty()) command.emplace_back("--test_timeout=15");
    // What the switches read (switched_mistakes.cc).
    command.push_back(absl::StrCat("--test_env=PLANTED_GUESTS=,",
                                   absl::StrJoin(guests_, ","), ","));
    command.emplace_back("--");
    command.insert(command.end(), users.begin(), users.end());
    ASSIGN_OR_RETURN(groundrules::CommandResult result, runner_->Run(command));
    // A machine of BuildBuddy may take a crash of the test for one of its own
    // and send no log. The log of an earlier run is then still there.
    // It is also there if the test did not build.
    static const absl::NoDestructor<RE2> kFailure(
        R"((?m)^ERROR: ([^\n]*) failed: )");
    static const absl::NoDestructor<RE2> kNoLog(
        R"(Testing (\S+) \(run (\d+) of \d+\)$)");
    Runs all;
    bool did_run = true;
    std::string_view output = result.output;
    std::string_view what;
    while (RE2::FindAndConsume(&output, *kFailure, &what)) {
      std::string label;
      int number = 0;
      if (RE2::PartialMatch(what, *kNoLog, &label, &number)) {
        all.lost.emplace(label, number);
      } else {
        did_run = false;
      }
    }
    // What `bazel test` ends with if a test failed.
    constexpr int kTestsFailed = 3;
    bool ended_well = result.exit_code == 0 || result.exit_code == kTestsFailed;
    if (!did_run || (!ended_well && all.lost.empty())) {
      return InternalErrorBuilder()
             << "the tests did not run: " << result.output;
    }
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
        absl::StatusOr<std::string> log = ReadFileToString(
            absl::StrCat(said.back(), "/", PathOf(user), "/run_", run, "_of_",
                         runs, "/test.log"));
        if (absl::IsNotFound(log.status())) {
          all.lost.emplace(user, run);
          continue;
        }
        RETURN_IF_ERROR(log.status());
        AddCaseResults(*log, all.results[run]);
      }
    }
    return all;
  }

  // Takes out of `others` each case that misses a mistake which a commit names
  // for `test`, if `test` catches it.
  absl::Status TryNamed(const std::string &test, const std::string &target,
                        const Names &users, std::vector<std::string> &others) {
    for (const NamedMistake &mistake : named_) {
      if (others.empty() || mistake.test != test) continue;
      std::string path = InTree(mistake.file);
      ASSIGN_OR_RETURN(std::string text, ReadFileToString(path));
      ASSIGN_OR_RETURN(std::string with, WithNamedMistake(text, mistake));
      RETURN_IF_ERROR(WriteStringToFile(path, with));
      // Both have the mistake. Bazel gives a test that it runs once no number.
      absl::StatusOr<Runs> runs = Run(users, /*runs=*/2);
      RETURN_IF_ERROR(WriteStringToFile(path, text));
      RETURN_IF_ERROR(runs.status());
      CaseResults cases = std::move(runs->results[1]);
      cases.merge(runs->results[2]);
      if (runs->lost.contains({target, 1}) &&
          runs->lost.contains({target, 2})) {
        return InternalErrorBuilder()
               << "the mistake that the Catches line of " << test
               << " names left no log of " << target;
      }
      auto own = cases.find(test);
      if (own == cases.end() || !own->second.failed) {
        say_(absl::StrCat(test, " does not fail with the mistake that its ",
                          "Catches line names in ", mistake.file));
        continue;
      }
      // One that did not run may catch it too.
      std::erase_if(others, [&](const std::string &other) {
        auto found = cases.find(other);
        return found != cases.end() && !found->second.failed;
      });
    }
    return absl::OkStatus();
  }

  groundrules::CommandRunner *runner_;
  const NewTestsOptions *options_;
  absl::FunctionRef<void(std::string_view)> say_;
  std::string base_;
  Names changed_;
  ChangedLines added_;
  Names tests_;  // all of the project
  std::vector<NamedMistake> named_;
  int cpu_seconds_ = 0;      // that a program may work for
  double most_seconds_ = 0;  // for the runs of a test file
  int planted_ = 0;          // in the last build
  Names guests_;  // of the tests that are compared, those that run in one
};

}  // namespace

absl::StatusOr<std::vector<Unproven>> FindUnproven(
    groundrules::CommandRunner &runner, const NewTestsOptions &options,
    absl::FunctionRef<void(std::string_view)> say) {
  return Range(runner, options, say).Judge();
}

}  // namespace bedrock
