// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/own_mistakes/new_tests.h"

#include <algorithm>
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
#include "tools/own_mistakes/case_outcomes.h"
#include "tools/own_mistakes/catches_lines.h"
#include "tools/own_mistakes/switched_mistakes.h"
#include "weakens/command_runner.h"

namespace bedrock {
namespace {

using Names = absl::btree_set<std::string>;

// chosen: a run of a small test takes a second on BuildBuddy, and 64 at once.
constexpr size_t kMostMistakes = 400;
// chosen: more than one leaves out the lines that the first errors hid.
constexpr int kMostBuilds = 8;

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

Names Lines(std::string_view output) {
  return absl::StrSplit(output, '\n', absl::SkipWhitespace());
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
  // moved to another file is not new.
  absl::StatusOr<std::vector<NewCase>> NewCases() {
    Names old;
    std::vector<NewCase> cases;
    for (const std::string &path : changed_) {
      if (!IsTestFile(path)) continue;
      std::vector<std::string> show = {"git", "show",
                                       absl::StrCat(base_, ":", path)};
      ASSIGN_OR_RETURN(groundrules::CommandResult before, runner_->Run(show));
      // A file that is new has no text there.
      if (before.exit_code == 0) {
        for (const groundrules::TestCase &test :
             groundrules::ReadTestCases(before.output)) {
          old.insert(absl::StrCat(test.suite, ".", test.name));
        }
      }
      absl::StatusOr<std::string> after = ReadFileToString(InTree(path));
      // Nor has one that is gone.
      if (absl::IsNotFound(after.status())) continue;
      RETURN_IF_ERROR(after.status());
      for (const groundrules::TestCase &test :
           groundrules::ReadTestCases(*after)) {
        cases.push_back(
            {.test = absl::StrCat(test.suite, ".", test.name), .file = path});
      }
    }
    std::erase_if(cases, [&](const NewCase &each) {
      return old.contains(each.test) ||
             absl::StrContains(each.test, ".DISABLED_");
    });
    return cases;
  }

  // The files that the unit test tests: of those that it uses directly, the
  // ones that the range changes. If it changes none, those with the name of the
  // test, or all.
  absl::StatusOr<Names> ProductFiles(const std::string &target) {
    ASSIGN_OR_RETURN(Names files,
                     Query(absl::StrCat("kind('source file', deps(", target,
                                        ", 2)) intersect //...:*")));
    absl::erase_if(
        files, [](const std::string &label) { return !IsProductFile(label); });
    Names changed;
    Names namesakes;
    for (const std::string &label : files) {
      if (changed_.contains(PathOf(label))) changed.insert(label);
      std::string_view stem = label;
      stem = stem.substr(0, stem.rfind('.'));
      if (absl::StrCat(stem, "_test") == target) namesakes.insert(label);
    }
    if (!changed.empty()) return changed;
    return namesakes.empty() ? files : namesakes;
  }

  absl::Status JudgeFile(const std::string &file,
                         const std::vector<std::string> &tests,
                         std::vector<Unproven> &unproven) {
    ASSIGN_OR_RETURN(Names targets,
                     Query(absl::StrCat("kind(cc_test, same_pkg_direct_rdeps(",
                                        file, "))")));
    if (targets.empty()) {
      say_(absl::StrCat("not judged, as no cc_test has it: ", file));
      return absl::OkStatus();
    }
    const std::string &target = *targets.begin();
    ASSIGN_OR_RETURN(Names files, ProductFiles(target));
    if (files.empty()) {
      say_(absl::StrCat("not judged, as it uses no code directly: ", target));
      return absl::OkStatus();
    }
    // The unit tests that use the same files directly, and none that reads
    // the source, such as a lint.
    ASSIGN_OR_RETURN(
        Names users,
        Query(absl::StrCat("kind(cc_test, rdeps(//..., kind('cc_library', "
                           "same_pkg_direct_rdeps(",
                           SetOf(files), ")), 1))")));
    users.insert(target);
    say_(absl::StrCat(target, ": ", tests.size(), " new cases, beside ",
                      users.size() - 1, " other tests of ",
                      absl::StrJoin(files, " ")));
    ASSIGN_OR_RETURN(CaseRecords records, PlantAll(files, users));
    for (const std::string &test : tests) {
      if (!records.contains(test)) {
        say_(absl::StrCat("not judged, as it does not pass: ", test));
        continue;
      }
      std::vector<std::string> others = MayRepeat(records, test);
      RETURN_IF_ERROR(TryNamed(test, target, users, others));
      if (others.empty()) continue;
      unproven.push_back(
          {.test = test,
           .target = target,
           .others = std::move(others),
           .caught = static_cast<int>(records[test].caught.size()),
           .planted = planted_});
    }
    return absl::OkStatus();
  }

  // Plants the mistakes that are found in `files` and says what each case of
  // `users` did with each.
  absl::StatusOr<CaseRecords> PlantAll(const Names &files, const Names &users) {
    PlantedFiles planted;
    size_t count = 0;
    for (const std::string &label : files) {
      Planted &file = planted[PathOf(label)];
      ASSIGN_OR_RETURN(file.text, ReadFileToString(InTree(PathOf(label))));
      file.mistakes = FindMistakes(file.text);
      count += file.mistakes.size();
    }
    // Every so many of them, so that they are of all the code.
    size_t step = count / kMostMistakes + 1;
    size_t at = 0;
    for (auto &[path, file] : planted) {
      std::erase_if(file.mistakes,
                    [&](const SwitchedMistake &) { return at++ % step != 0; });
    }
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
            InTree(path), WithSwitches(file.text, file.mistakes)));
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
        dropped += DropRefused(ErrorLines(result.output, path), file.mistakes);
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

  // Takes out the mistakes at `lines`: on each line that has one, the returns
  // of a default alone, which many types refuse, so that the others get another
  // build. If no line has a mistake, the first one behind each goes: the
  // compiler may name the start of what a mistake is in.
  static size_t DropRefused(const absl::btree_set<int> &lines,
                            std::vector<SwitchedMistake> &mistakes) {
    size_t before = mistakes.size();
    for (int line : lines) {
      auto is_there = [&](const SwitchedMistake &mistake) {
        return mistake.first_line <= line && line <= mistake.last_line;
      };
      size_t defaults =
          std::erase_if(mistakes, [&](const SwitchedMistake &mistake) {
            return is_there(mistake) && mistake.kind == MistakeKind::kDefault;
          });
      if (defaults == 0) std::erase_if(mistakes, is_there);
    }
    if (mistakes.size() != before) return before - mistakes.size();
    for (int line : lines) {
      auto behind = absl::c_find_if(mistakes, [&](const SwitchedMistake &one) {
        return one.first_line > line;
      });
      if (behind != mistakes.end()) mistakes.erase(behind);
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
         // chosen: a mistake can make a test wait for ever, and a unit test
         // takes less than a second.
         "--test_timeout=15",
         // A shard has its log elsewhere.
         "--test_sharding_strategy=disabled",
         absl::StrCat("--runs_per_test=", runs), "--"});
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
  std::vector<NamedMistake> named_;
  int planted_ = 0;  // in the last build
};

}  // namespace

absl::StatusOr<std::vector<Unproven>> FindUnproven(
    groundrules::CommandRunner &runner, const NewTestsOptions &options,
    absl::FunctionRef<void(std::string_view)> say) {
  return Range(runner, options, say).Judge();
}

}  // namespace bedrock
