// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof was tried: what is claimed is about commands of git and Bazel, and
// the files that they leave.
#include "tools/redundant_tests/new_tests.h"

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/container/btree_map.h"
#include "absl/functional/any_invocable.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_join.h"
#include "absl/strings/str_replace.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/status.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/whole_file.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "weakens/command_runner.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::StatusIs;
using ::testing::AllOf;
using ::testing::Contains;
using ::testing::ElementsAre;
using ::testing::Field;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::Not;
using ::testing::SizeIs;

using Cases = absl::btree_map<std::string, std::string>;

// What Bazel ends with: a test failed, a machine of BuildBuddy sent no log, and
// one that means neither (src/main/protobuf/failure_details.proto of Bazel).
constexpr int kTestsFailed = 3;
constexpr int kRemoteError = 34;
constexpr int kOtherError = 38;
// What git ends with when it cannot do what is asked.
constexpr int kGitFailed = 128;

// What Bazel says of a run whose log BuildBuddy did not send.
std::string Lost(std::string_view target, int run) {
  return absl::StrCat("ERROR: a/BUILD:1:1: Testing ", target, " (run ", run,
                      " of 6) failed: (Exit 34): Remote Execution Failure:\n"
                      "Unavailable: command was terminated by SIGSEGV\n");
}

// Stands in for git and Bazel.
class FakeTools : public groundrules::CommandRunner {
 public:
  explicit FakeTools(std::string tree) : tree_(std::move(tree)) {}

  absl::StatusOr<groundrules::CommandResult> Run(
      std::span<const std::string> argv) override {
    std::string command = absl::StrJoin(argv, " ");
    commands.push_back(command);
    if (commands.size() == fails_at) return AbortedErrorBuilder() << command;
    if (argv[0] != "git" && argv[1] == "build") return Build();
    if (absl::StrContains(command, " --output=build ")) {
      return groundrules::CommandResult{.output = printed()};
    }
    if (argv[0] != "git" && argv[1] == "test") {
      if (absl::StrContains(command, "planted_list=1")) {
        return groundrules::CommandResult{.exit_code = listed_exit_code,
                                          .output = listed};
      }
      bool is_first = !absl::StrContains(command, " --runs_per_test=");
      return is_first ? FirstTest(argv) : Test(argv);
    }
    for (const auto &[part, result] : answers) {
      if (absl::StrContains(command, part)) return result;
    }
    return groundrules::CommandResult{.exit_code = 1, .output = "what?"};
  }

  // What a command that has the text prints. The first that fits is taken.
  std::vector<std::pair<std::string, groundrules::CommandResult>> answers;
  absl::AnyInvocable<groundrules::CommandResult(size_t, std::string_view) const>
      build =
          [](size_t, std::string_view) { return groundrules::CommandResult{}; };
  // How each case of a target ends in a run, OK or FAILED. The number of the
  // run is 0 without a mistake, and `code` is that of a/b.cc.
  absl::AnyInvocable<Cases(std::string_view target, int run,
                           std::string_view code) const>
      ends;
  // What Bazel prints of the rule of a test.
  absl::AnyInvocable<std::string() const> printed = [] { return std::string(); };
  // How a run of the tests ends, the first time.
  groundrules::CommandResult tested = {.exit_code = kTestsFailed};
  // Whether a run crashes, which stops all that come after it.
  absl::AnyInvocable<bool(std::string_view target, int run, int mistake) const>
      crashes = [](std::string_view, int, int) { return false; };
  // What the proofs say of the mistakes that they have, and how Bazel ends
  // then.
  std::string listed;
  int listed_exit_code = 0;
  // What Bazel says of a target before the mistakes, if it is not that it
  // passed at once.
  absl::btree_map<std::string, std::string> passes;
  // What it prints of the tests that fail then.
  std::string first_output;
  // How Bazel ends then, and a target that it says nothing of.
  int first_exit_code = 0;
  std::string left_out;
  std::vector<std::string> commands;
  std::vector<std::string> built;
  // The command that cannot be run, by its place from 1.
  size_t fails_at = 0;

 private:
  // What a command asks of a run of tests.
  struct Asked {
    int runs = 0;
    // The mistakes of the runs, if they are not all.
    std::vector<int> numbers = {};
    std::vector<std::string_view> targets = {};
    // The cases to run, if they are not all.
    std::string_view filter = {};
  };

  static Asked Parse(std::span<const std::string> argv) {
    Asked asked;
    for (std::string_view word : argv) {
      if (word.starts_with("//")) asked.targets.push_back(word);
      if (absl::ConsumePrefix(&word, "--runs_per_test=")) {
        EXPECT_TRUE(absl::SimpleAtoi(word, &asked.runs));
      }
      if (absl::ConsumePrefix(&word, "--test_filter=")) asked.filter = word;
      if (!absl::ConsumePrefix(&word, "--test_env=PLANTED_NUMBERS=") &&
          !absl::ConsumePrefix(&word, "--test_arg=--planted_numbers=")) {
        continue;
      }
      for (std::string_view each :
           absl::StrSplit(word, ',', absl::SkipEmpty())) {
        EXPECT_TRUE(absl::SimpleAtoi(each, &asked.numbers.emplace_back()));
      }
    }
    return asked;
  }

  absl::StatusOr<groundrules::CommandResult> Build() {
    ASSIGN_OR_RETURN(std::string code,
                     ReadFileToString(absl::StrCat(tree_, "/a/b.cc")));
    built.push_back(code);
    return build(built.size(), code);
  }

  groundrules::CommandResult FirstTest(std::span<const std::string> argv) {
    groundrules::CommandResult result = {.exit_code = first_exit_code,
                                         .output = first_output};
    bool logs = absl::c_linear_search(argv, "--test_output=all");
    for (std::string_view target : Parse(argv).targets) {
      if (target == left_out) continue;
      auto [found, _] = passes.try_emplace(target, "PASSED in 0.1s");
      // A test without a case has no log here, as one that does not run.
      std::string log = logs ? LogOf(ends(target, 0, "")) : "";
      if (!log.empty()) {
        // Bazel's ruler under a log.
        constexpr size_t kRuler = 80;
        absl::StrAppend(&result.output, "==================== Test output for ",
                        target, ":\n", log, std::string(kRuler, '='), "\n");
      }
      absl::StrAppend(&result.output, target, "    ", found->second, "\n");
    }
    return result;
  }

  absl::StatusOr<groundrules::CommandResult> Test(
      std::span<const std::string> argv) {
    Asked asked = Parse(argv);
    ASSIGN_OR_RETURN(std::string code,
                     ReadFileToString(absl::StrCat(tree_, "/a/b.cc")));
    for (std::string_view target : asked.targets) {
      for (int run = 1; run <= asked.runs; ++run) {
        int mistake = run == asked.runs ? 0 : run;
        if (mistake > 0 && !asked.numbers.empty()) {
          mistake = asked.numbers[static_cast<size_t>(run) - 1];
        }
        if (crashes(target, run, mistake)) {
          return groundrules::CommandResult{.exit_code = kRemoteError,
                                            .output = Lost(target, run)};
        }
        RETURN_IF_ERROR(
            WriteLog(target, absl::StrCat(run, "_of_", asked.runs),
                     Filtered(ends(target, mistake, code), asked.filter)));
      }
    }
    // A 0 is of a mistake that is left out now.
    bool is_again = absl::c_linear_search(asked.numbers, 0);
    return is_again ? groundrules::CommandResult{.exit_code = kTestsFailed}
                    : tested;
  }

  static bool IsStuck(const Cases &cases) {
    return absl::c_any_of(
        cases, [](const auto &each) { return each.second == "RUN"; });
  }

  // Those of `cases` that run with the filter, which has them or leaves them
  // out. If that leaves out the one that has no end, no guard stops the run.
  static Cases Filtered(Cases cases, std::string_view filter) {
    if (filter.empty()) return cases;
    bool is_out = absl::ConsumePrefix(&filter, "-");
    std::vector<std::string_view> names = absl::StrSplit(filter, ':');
    bool was_stuck = IsStuck(cases);
    absl::erase_if(cases, [&](const auto &each) {
      return !each.second.empty() && each.second != "EXIT" &&
             absl::c_linear_search(names, each.first) == is_out;
    });
    if (was_stuck && !IsStuck(cases)) {
      absl::erase_if(cases,
                     [](const auto &each) { return each.second.empty(); });
    }
    // gtest says it, also when no case is left.
    cases["Note: Google Test filter"] = "";
    return cases;
  }

  // The log of a program with these cases; none without a case.
  static std::string LogOf(const Cases &cases) {
    if (cases.empty()) return "";
    std::string log;
    bool is_whole = true;
    for (const auto &[name, end] : cases) {
      if (end.empty() || end == "EXIT") {
        absl::StrAppend(&log, name, "\n");
        if (end == "EXIT") return log;
        continue;
      }
      absl::StrAppend(&log, "[ RUN      ] ", name, "\n");
      // No case after it runs.
      if (end == "CRASH") return log;
      if (end == "RUN") {
        is_whole = false;
        continue;
      }
      absl::StrAppend(&log, end == "OK" ? "[       OK ] " : "[  FAILED  ] ",
                      name, " (0 ms)\n");
    }
    if (is_whole) absl::StrAppend(&log, "[==========] the tests ran.\n");
    return log;
  }

  // Without a case, the run has no log. A case that ends with RUN has no end,
  // and neither has the run then. One that ends with CRASH ends the program.
  // One that ends with nothing is a line of the log and no case, and so is one
  // with EXIT, which ends the program.
  absl::Status WriteLog(std::string_view target, std::string_view run,
                        const Cases &cases) const {
    if (cases.empty()) return absl::OkStatus();
    std::string log = LogOf(cases);
    std::string directory = absl::StrCat(
        tree_, "/logs/", absl::StrReplaceAll(target, {{"//", ""}, {":", "/"}}));
    RETURN_IF_ERROR(MakeIfMissing(directory));
    absl::StrAppend(&directory, "/run_", run);
    RETURN_IF_ERROR(MakeIfMissing(directory));
    return WriteStringToFile(absl::StrCat(directory, "/test.log"), log);
  }

  static absl::Status MakeIfMissing(const std::string &directory) {
    absl::Status made = MakeDirectory(directory);
    return absl::IsAlreadyExists(made) ? absl::OkStatus() : made;
  }

  std::string tree_;
};

// How a case or a proof ends.
std::string_view EndOf(bool is_caught) { return is_caught ? "FAILED" : "OK"; }

// That many times the line.
std::string Lines(std::string_view line, int count) {
  std::string text;
  for (int i = 0; i < count; ++i) absl::StrAppend(&text, line);
  return text;
}

// Three mistakes: `a` is always false, or always true, and 2 is 3.
constexpr std::string_view kCode =
    "int F(bool a) {\n  if (a) return 0;\n  return G(\n      2);\n}\n";

// How many mistakes there are.
auto PlantedMost(int most) {
  return ::testing::AllOf(
      HasSubstr(absl::StrCat("IsPlanted_(", most, ")")),
      Not(HasSubstr(absl::StrCat("IsPlanted_(", most + 1, ")"))));
}

// a/b_test.cc has S.New since the range, and S.Old and S.Moved since before.
class FindUnprovenTest : public ::testing::Test {
 protected:
  void SetUp() override {
    for (std::string_view directory : {"", "/a", "/logs", "/logs/a"}) {
      ASSERT_THAT(MakeDirectory(absl::StrCat(tree_, directory)), IsOk());
    }
    Write("a/b.cc", kCode);
    Write("a/b.h", "int F(bool a);\n");
    Write("a/b_test.cc",
          "TEST(S, Old) { Old(); }\nTEST(S, Moved) { Moved(); }\n"
          "TEST(S, New) { New(); }\nTEST(S, DISABLED_New) { Off(); }\n"
          "TEST(DISABLED_T, Off) { Off(); }\n");
    tools_.answers = {
        {"git status", {}},
        {"git merge-base main HEAD", {.output = "f00d\n"}},
        {"git diff --name-only --no-renames f00d HEAD",
         {.output = "a/b.cc\na/b_test.cc\na/gone_test.cc\na/test_helper.h\n"}},
        {"git log --format=%B f00d..HEAD", {}},
        {"git log --format=%x00 --name-only --no-renames f00d..HEAD", {}},
        {"git show f00d:a/b_test.cc", {.output = "TEST(S, Old) { Old(); }\n"}},
        {"git show f00d:a/gone_test.cc",
         {.output = "TEST(S, Moved) { Moved(); }\n"}},
        {"git diff --unified=0 --no-renames f00d HEAD", {}},
        {"tests(//...)",
         {.output = "//a:b_test\n//a:c_test\n//a:guest_test\n"}},
        {"let all = same_pkg_direct_rdeps(a/b_test.cc) in kind(cc_test, ",
         {.output = "WARNING: something\n//a:b_test\n"}},
        {"kind('source file', deps(//a:b_test, 2))",
         {.output = "//a:b.cc\n//a:b.h\n//a:b_test.cc\n//a:c.cc\n"
                    "//a:test_helper.h\n"}},
        {" --notool_deps kind('source file', deps(//a:b_test)) ", {}},
        {"rdeps(//..., kind('cc_library', "
         "same_pkg_direct_rdeps(set(//a:b.cc))), 1)",
         {.output = "//a:b_test\n//a:c_test\n//a:tool_bin\n"}},
        {"attr(testonly, 1, $libs)", {}},
        {"attr(generator_function, ", {}},
        // All that are compared are small and have no shards.
        {"attr(size, ", {}},
        {"attr(tags, ", {}},
        {"kind('cc_library', same_pkg_direct_rdeps(a/", {}},
        {" rdeps(deps(set(", {}},
        {" --notool_deps let proofs = kind(planted_proof_test, rdeps(//..., "
         "set(//a:b.cc), ",
         {}},
        {"bazel info", {.output = absl::StrCat(tree_, "/logs\n")}},
    };
    // By default the new case and an old one catch the same mistake.
    tools_.ends = [](std::string_view target, int run, std::string_view) {
      if (target == "//a:c_test") return Cases{{"C.Other", "OK"}};
      std::string end = run == 1 ? "FAILED" : "OK";
      return Cases{{"S.Old", end}, {"S.Moved", "OK"}, {"S.New", end}};
    };
  }

  void Write(std::string_view file, std::string_view text) {
    ASSERT_THAT(WriteStringToFile(absl::StrCat(tree_, "/", file), text),
                IsOk());
  }

  // Has a command with the text print something else.
  void Answer(std::string_view part, groundrules::CommandResult result) {
    tools_.answers.insert(tools_.answers.begin(),
                          {std::string(part), std::move(result)});
  }

  // Has the range be of commits that change these files, one file in a line.
  void Commits(const std::vector<std::string_view> &each) {
    std::string output;
    for (std::string_view files : each) {
      absl::StrAppend(&output, std::string_view("\0\n", 2), files);
    }
    Answer("git log --format=%x00", {.output = std::move(output)});
  }

  // Has a commit name a mistake for `test`: that F's argument has no name.
  void Name(std::string_view test, std::string_view file = "a/b.cc") {
    Answer("git log",
           {.output = absl::StrCat(
                "a: b\n\nCatches: ", test, " in ", file,
                ": `F(bool a)` becomes `F(bool)`; kind: none: x\n")});
  }

  // How the cases of a/b_test.cc end with the mistake that is named.
  void EndWithIt(Cases cases) {
    tools_.ends = [by_default = std::move(tools_.ends),
                   with_it = std::move(cases)](std::string_view target, int run,
                                               std::string_view code) {
      bool has_it =
          target == "//a:b_test" && absl::StrContains(code, "F(bool)");
      return has_it ? with_it : by_default(target, run, code);
    };
  }

  absl::StatusOr<std::vector<Unproven>> Find() {
    unjudged_.clear();
    return FindUnproven(
        tools_, {.tree = tree_, .base = "main"},
        [&](std::string_view line) { said_.emplace_back(line); }, &unjudged_);
  }

  // Of the commands that Find() runs, one after the other.
  void ExpectEachFailureIsTheResult() {
    tools_.commands.clear();
    ASSERT_THAT(Find(), IsOk());
    size_t commands = tools_.commands.size();
    for (size_t at = 1; at <= commands; ++at) {
      tools_.commands.clear();
      tools_.fails_at = at;
      EXPECT_THAT(Find(), StatusIs(absl::StatusCode::kAborted)) << at;
      EXPECT_THAT(ReadFileToString(absl::StrCat(tree_, "/a/b.cc")),
                  ::absl_testing::IsOkAndHolds(kCode));
    }
  }

  std::string tree_ = absl::StrCat(
      ::testing::TempDir(), "/",
      ::testing::UnitTest::GetInstance()->current_test_info()->name());
  FakeTools tools_ = FakeTools(tree_);
  std::vector<std::string> said_;
  std::vector<std::string> unjudged_;
};

TEST_F(FindUnprovenTest, NamesTheNewCaseThatAnotherSubsumes) {
  // Bazel says that none failed.
  tools_.tested = {};
  ASSERT_OK_AND_ASSIGN(std::vector<Unproven> unproven, Find());
  ASSERT_THAT(unproven, SizeIs(1));
  EXPECT_EQ(unproven[0].test, "S.New");
  EXPECT_EQ(unproven[0].target, "//a:b_test");
  EXPECT_THAT(unproven[0].others, ElementsAre("S.Old"));
  EXPECT_EQ(unproven[0].caught, 1);
  EXPECT_EQ(unproven[0].planted, 5);
  // The mistakes were there, and are gone.
  EXPECT_THAT(tools_.built, ElementsAre(HasSubstr("IsPlanted_(5)")));
  EXPECT_THAT(ReadFileToString(absl::StrCat(tree_, "/a/b.cc")),
              ::absl_testing::IsOkAndHolds(kCode));
  EXPECT_THAT(
      tools_.commands,
      Contains(AllOf(HasSubstr("bazel test "), HasSubstr(" --runs_per_test=6 "),
                     Not(HasSubstr("PLANTED_NUMBERS")),
                     testing::EndsWith(" -- //a:b_test"))));
  // No check of the sources reads a planted mistake.
  EXPECT_THAT(tools_.commands,
              Not(Contains(AllOf(HasSubstr(" --copt=-ferror-limit=0 "),
                                 Not(HasSubstr(" --norun_validations "))))));
  // A short limit must not share the test cache; dircachefs's tools/bazel
  // refuses it without --nocache_test_results.
  EXPECT_THAT(tools_.commands,
              Not(Contains(AllOf(HasSubstr(" --test_timeout="),
                                 Not(HasSubstr(" --nocache_test_results "))))));
  // The other test has only what the new case catches.
  EXPECT_THAT(tools_.commands,
              Contains(AllOf(HasSubstr(" --runs_per_test=2 "),
                             HasSubstr(" --test_env=PLANTED_NUMBERS=,1, "),
                             testing::EndsWith(" -- //a:c_test"))));
}

TEST_F(FindUnprovenTest, AMistakeThatTheOthersMissProvesACase) {
  tools_.ends = [](std::string_view target, int run, std::string_view) {
    if (target == "//a:c_test") return Cases{{"C.Other", "FAILED"}};
    return Cases{{"S.Old", run == 1 ? "FAILED" : "OK"},
                 {"S.New", run == 2 ? "FAILED" : "OK"}};
  };
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  // C.Other says nothing of what a mistake does.
  EXPECT_THAT(said_, Contains("not compared, as it fails without a mistake: "
                              "C.Other"));
}

TEST_F(FindUnprovenTest, LeavesOutTheMistakesThatDoNotCompile) {
  tools_.build = [](size_t build, std::string_view) {
    groundrules::CommandResult result = {.exit_code = 1};
    // At mistakes, and then in front of one, and in another file.
    if (build == 1) result.output = "a/b.cc:2:7: error: no\n";
    if (build == 2) {
      result.output = "./a/b.cc:1:1: note: no\na/x.cc:3:1: error: no\n";
    }
    if (build > 2) result.exit_code = 0;
    return result;
  };
  ASSERT_OK_AND_ASSIGN(std::vector<Unproven> unproven, Find());
  ASSERT_THAT(unproven, SizeIs(1));
  EXPECT_EQ(unproven[0].planted, 1);
  EXPECT_THAT(said_, Contains("left out, as they do not compile: 3"));
  EXPECT_THAT(said_, Contains("left out, as they do not compile: 1"));
}

TEST_F(FindUnprovenTest, LeavesOutMoreAndMoreAroundAnErrorThatStays) {
  constexpr int kLines = 30;
  std::string code = Lines("f(1);\n", kLines);
  Write("a/b.cc", code);
  tools_.build = [](size_t, std::string_view built) {
    return groundrules::CommandResult{
        .exit_code = absl::StrContains(built,
                                       "\nf(1);\nf(1);\nf(1);\nf(1);\n"
                                       "f(1);\nf(1);\nf(1);\nf(1);\n")
                         ? 0
                         : 1,
        .output = "a/b.cc:15:1: error: no\n"};
  };
  EXPECT_THAT(Find(), IsOk());
  EXPECT_THAT(tools_.built, SizeIs(5));
}

TEST_F(FindUnprovenTest, ADefaultThatDoesNotCompileLeavesTheOthersOfItsLine) {
  tools_.build = [](size_t build, std::string_view) {
    return groundrules::CommandResult{.exit_code = build == 1 ? 1 : 0,
                                      .output = "a/b.cc:4:7: error: no\n"};
  };
  EXPECT_THAT(Find(), IsOk());
  EXPECT_THAT(tools_.built,
              ElementsAre(HasSubstr("return {};"),
                          AllOf(Not(HasSubstr("return {};")),
                                HasSubstr("(2 + (IsPlanted_(4)"))));
}

// A statement of several lines, with a lambda that has statements of its own.
constexpr std::string_view kCall =
    "int G() {\n"
    "  return Call(\n"
    "      [](int x) {\n"
    "        return x != 1;\n"
    "      },\n"
    "      \"what\",\n"
    "      2);\n"
    "}\n";

TEST_F(FindUnprovenTest, AnErrorAtTheStartOfACallTakesWhatCanChangeATypeInIt) {
  Write("a/b.cc", kCall);
  // As of a text that has to be a literal: at the call, and a note elsewhere.
  tools_.build = [](size_t, std::string_view built) {
    return groundrules::CommandResult{
        .exit_code = absl::StrContains(built, R"("" : "what")") ? 1 : 0,
        .output = "a/b.cc:2:10: error: no matching function\n"
                  "a/b.cc:1:5: note: candidate\n"};
  };
  EXPECT_THAT(Find(), IsOk());
  ASSERT_THAT(tools_.built, SizeIs(2));
  EXPECT_THAT(tools_.built[1],
              AllOf(Not(HasSubstr(R"("" : "what")")),
                    HasSubstr("static_cast<bool>(x != "),
                    HasSubstr("(2 + (IsPlanted_(")));
  EXPECT_THAT(said_, Contains("left out, as they do not compile: 1"));
  EXPECT_THAT(said_, Contains(R"(left out: a/b.cc, line 6: `"what"` is empty)"));
}

TEST_F(FindUnprovenTest, AStatementWithNothingMoreThatChangesATypeGoesWhole) {
  Write("a/b.cc", kCall);
  tools_.build = [](size_t, std::string_view built) {
    return groundrules::CommandResult{
        .exit_code = absl::StrContains(built, "(2 + (IsPlanted_(") ? 1 : 0,
        .output = "a/b.cc:2:10: error: no matching function\n"};
  };
  EXPECT_THAT(Find(), IsOk());
  ASSERT_THAT(tools_.built, SizeIs(3));
  // The lambda's body is not of the statement.
  EXPECT_THAT(tools_.built[2], HasSubstr("static_cast<bool>(x != "));
}

TEST_F(FindUnprovenTest, EveryKindThatCanChangeATypeGoesAtOnce) {
  Write("a/b.cc",
        "int G(int a) {\n"
        "  if (a) return 0;\n"
        "  else\n"
        "    return Call('c', \"a|b\", 2);\n"
        "}\n");
  tools_.build = [](size_t, std::string_view built) {
    return groundrules::CommandResult{
        .exit_code = absl::StrContains(built, R"('\1')") ? 1 : 0,
        .output = "a/b.cc:3:3: error: no\n"};
  };
  EXPECT_THAT(Find(), IsOk());
  EXPECT_THAT(said_, Contains("left out, as they do not compile: 5"));
  ASSERT_THAT(tools_.built, SizeIs(2));
  EXPECT_THAT(tools_.built[1], HasSubstr("(2 + (IsPlanted_("));
}

TEST_F(FindUnprovenTest, ANoteTakesNoMistakeWhileAnErrorDoes) {
  Write("a/b.cc", kCall);
  tools_.build = [](size_t build, std::string_view) {
    return groundrules::CommandResult{
        .exit_code = build == 1 ? 1 : 0,
        .output = "a/b.cc:6:7: error: no\na/b.cc:7:7: note: see\n"};
  };
  EXPECT_THAT(Find(), IsOk());
  ASSERT_THAT(tools_.built, SizeIs(2));
  EXPECT_THAT(tools_.built[1], HasSubstr("(2 + (IsPlanted_("));
}

// A function that the compiler runs for a constant, which cannot ask whether a
// mistake is on. The error is at the constant, and a note names the mistake.
TEST_F(FindUnprovenTest, AMistakeInWhatAConstantNeedsGoesAlone) {
  Write("a/b.cc",
        "constexpr int Mask(int a) {\n"
        "  return a + 1;\n"
        "}\n"
        "void G() {\n"
        "  constexpr int kMask =\n"
        "      Mask(kBits);\n"
        "  F(kMask, 2);\n"
        "}\n");
  tools_.build = [](size_t, std::string_view built) {
    return groundrules::CommandResult{
        .exit_code = absl::StrContains(built, "(1 + (IsPlanted_(") ? 1 : 0,
        .output =
            // Of a warning.
            "a/b.cc:2:14: note: non-constexpr function 'IsPlanted_' "
            "cannot be used in a constant expression\n"
            "a/b.cc:7:3: error: must be a constant expression\n"
            "a/b.cc:2:14: note: non-constexpr function 'IsPlanted_' "
            "cannot be used in a constant expression\n"
            "a/b.cc:7:3: note: in call to 'Mask(6)'\n"};
  };
  EXPECT_THAT(Find(), IsOk());
  ASSERT_THAT(tools_.built, SizeIs(2));
  EXPECT_THAT(tools_.built[1], AllOf(HasSubstr("if (!IsPlanted_("),
                                     HasSubstr("(2 + (IsPlanted_(")));
}

// The compiler stops at the first mistake that it meets there.
TEST_F(FindUnprovenTest, AMistakeOnEachLineOfSuchAFunctionGoesInTime) {
  constexpr int kLines = 20;
  Write("a/b.cc", absl::StrCat(Lines("a += f[3];\n", kLines), "G();\n"));
  tools_.build = [](size_t, std::string_view built) {
    // Of what was written, as the switch has lines of its own before it.
    size_t at = built.find("a += f[(3 + ");
    if (at == std::string_view::npos) return groundrules::CommandResult{};
    std::string_view before = built.substr(0, at);
    before.remove_prefix(before.rfind("#line 1"));
    auto line = absl::c_count(before, '\n');
    return groundrules::CommandResult{
        .exit_code = 1,
        .output = absl::StrCat("a/b.cc:21:1: error: must be a constant\n"
                               "a/b.cc:",
                               line,
                               ":1: note: non-constexpr function 'IsPlanted_' "
                               "cannot be used in a constant expression\n")};
  };
  EXPECT_THAT(Find(), IsOk());
}

// The constant is in one file, and the function in another.
TEST_F(FindUnprovenTest, AMistakeInAnotherFileThatAConstantNeedsGoesAlone) {
  Write("a/c.cc", "inline constexpr int Mask(int a) {\n  return a + 1;\n}\n");
  Write("a/b.cc", "void G() {\n  F(2);\n}\n");
  Answer("git diff --name-only --no-renames f00d HEAD",
         {.output = "a/b.cc\na/c.cc\na/b_test.cc\n"});
  Answer("same_pkg_direct_rdeps(set(//a:b.cc //a:c.cc)))",
         {.output = "//a:b_test\n"});
  Answer("set(//a:b.cc //a:c.cc), ", {});
  tools_.build = [](size_t build, std::string_view) {
    return groundrules::CommandResult{
        .exit_code = build == 1 ? 1 : 0,
        .output = "a/b.cc:2:3: error: must be a constant expression\n"
                  "./a/c.cc:2:14: note: non-constexpr function 'IsPlanted_' "
                  "cannot be used in a constant expression\n"
                  "a/b.cc:2:3: note: in call to 'Mask(6)'\n"
                  "a/b.cc:3:1: note: declared here\n"};
  };
  EXPECT_THAT(Find(), IsOk());
  ASSERT_THAT(tools_.built, SizeIs(2));
  EXPECT_THAT(tools_.built[1], HasSubstr("(2 + (IsPlanted_("));
}

TEST_F(FindUnprovenTest, ABuildThatNoMistakeBreaksIsAnError) {
  tools_.build = [](size_t, std::string_view) {
    return groundrules::CommandResult{.exit_code = 1,
                                      .output = "a/b.cc:99:1: error: no\n"};
  };
  EXPECT_THAT(Find(), StatusIs(absl::StatusCode::kInternal,
                               HasSubstr("does not build with the mistakes")));
  EXPECT_THAT(ReadFileToString(absl::StrCat(tree_, "/a/b.cc")),
              ::absl_testing::IsOkAndHolds(kCode));
}

TEST_F(FindUnprovenTest, GivesUpOnABuildThatFailsAgainAndAgain) {
  constexpr int kLines = 200;
  std::string code = Lines("f(1);\n", kLines);
  Write("a/b.cc", code);
  tools_.build = [](size_t, std::string_view) {
    return groundrules::CommandResult{.exit_code = 1,
                                      .output = "a/b.cc:0:1: error: no\n"};
  };
  EXPECT_THAT(Find(), StatusIs(absl::StatusCode::kInternal,
                               HasSubstr("still does not build after 8")));
}

TEST_F(FindUnprovenTest, PlantsNoMoreThanItCanRun) {
  constexpr int kLines = 1000;
  std::string code = Lines("x = a[1];\n", kLines);
  Write("a/b.cc", code);
  ASSERT_OK_AND_ASSIGN(std::vector<Unproven> unproven, Find());
  ASSERT_THAT(unproven, SizeIs(1));
  // Of 3,000, all that three more builds can take.
  EXPECT_EQ(unproven[0].planted, 1600);
  EXPECT_THAT(tools_.built, ElementsAre(PlantedMost(400), PlantedMost(400),
                                        PlantedMost(400), PlantedMost(400)));
}

TEST_F(FindUnprovenTest, TriesTheOtherMistakesBeforeItRefuses) {
  constexpr int kLines = 250;
  std::string code = Lines("f(1);\n", kLines);
  Write("a/b.cc", code);
  // Both catch the first of each build, and one of the last of all too.
  auto last_catches = [&](std::string_view name) {
    tools_.ends = [test = std::string(name)](std::string_view, int run,
                                             std::string_view planted) {
      bool is_last = run == 2 && !absl::StrContains(planted, "IsPlanted_(400)");
      Cases cases = {{"S.New", run == 1 ? "FAILED" : "OK"},
                     {"S.Old", run == 1 ? "FAILED" : "OK"}};
      if (is_last) cases[test] = "FAILED";
      return cases;
    };
  };
  // The first that tells them apart is enough.
  tools_.ends = [](std::string_view, int run, std::string_view) {
    return Cases{{"S.New", run == 1 ? "FAILED" : "OK"}, {"S.Old", "OK"}};
  };
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  EXPECT_THAT(tools_.built, SizeIs(1));
  tools_.built.clear();
  last_catches("S.New");
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  EXPECT_THAT(tools_.built, SizeIs(2));
  last_catches("S.Old");
  ASSERT_OK_AND_ASSIGN(std::vector<Unproven> unproven, Find());
  ASSERT_THAT(unproven, SizeIs(1));
  EXPECT_THAT(unproven[0].others, ElementsAre("S.Old"));
  EXPECT_EQ(unproven[0].caught, 2);
  EXPECT_EQ(unproven[0].planted, 499);
}

TEST_F(FindUnprovenTest, AMistakeThatTheAuthorNamesDecides) {
  Name("S.New");
  EndWithIt({{"S.New", "FAILED"}, {"S.Old", "OK"}, {"S.Moved", "OK"}});
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  // One log of the two is enough.
  tools_.tested = {.exit_code = kRemoteError, .output = Lost("//a:b_test", 1)};
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  EXPECT_THAT(ReadFileToString(absl::StrCat(tree_, "/a/b.cc")),
              ::absl_testing::IsOkAndHolds(kCode));
}

TEST_F(FindUnprovenTest, AMistakeThatOthersMayCatchTooDecidesNothing) {
  Name("S.New");
  // S.Moved catches nothing else, and so has missed what S.New catches.
  for (const Cases &cases : {Cases{{"S.New", "FAILED"}, {"S.Old", "FAILED"}},
                             Cases{{"S.New", "FAILED"}, {"S.Moved", "OK"}}}) {
    EndWithIt(cases);
    EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(SizeIs(1)));
  }
}

// A test of what a rule or an aspect makes: none is planted there.
TEST_F(FindUnprovenTest, AMistakeInARuleOfBazelDecidesToo) {
  std::string rule = absl::StrCat(tree_, "/a/rule.bzl");
  Write("a/rule.bzl", "def F(bool a)\n");
  Name("S.New", "a/rule.bzl");
  tools_.ends = [&](std::string_view target, int run, std::string_view) {
    if (target == "//a:c_test") return Cases{{"C.Other", "OK"}};
    absl::StatusOr<std::string> text = ReadFileToString(rule);
    bool has_it = text.ok() && absl::StrContains(*text, "F(bool)");
    return Cases{{"S.New", has_it || run == 1 ? "FAILED" : "OK"},
                 {"S.Old", !has_it && run == 1 ? "FAILED" : "OK"}};
  };
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  EXPECT_THAT(ReadFileToString(rule),
              ::absl_testing::IsOkAndHolds("def F(bool a)\n"));
}

// A test of a library that is patched here, or of code for another machine, which
// it runs in an emulator: none is planted there.
TEST_F(FindUnprovenTest, AMistakeInAPatchOrInCDecidesToo) {
  for (std::string_view name : {"a/fix.patch", "a/card.c", "a/card.S"}) {
    SCOPED_TRACE(name);
    std::string path = absl::StrCat(tree_, "/", name);
    Write(name, "+  F(bool a);\n");
    Name("S.New", name);
    tools_.ends = [&](std::string_view target, int run, std::string_view) {
      if (target == "//a:c_test") return Cases{{"C.Other", "OK"}};
      absl::StatusOr<std::string> text = ReadFileToString(path);
      bool has_it = text.ok() && absl::StrContains(*text, "F(bool)");
      return Cases{{"S.New", has_it || run == 1 ? "FAILED" : "OK"},
                   {"S.Old", !has_it && run == 1 ? "FAILED" : "OK"}};
    };
    EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  }
}

// Without the name it catches nothing, so that any other may repeat it.
TEST_F(FindUnprovenTest, OfACaseThatCatchesOnlyWhatIsNamedThatDecides) {
  Name("S.New");
  Answer("kind(planted_proof_test, ", {.output = "//a:p_test_planted\n"});
  std::string other;
  tools_.ends = [&](std::string_view target, int, std::string_view code) {
    std::string end = absl::StrContains(code, "F(bool)") ? "FAILED" : "OK";
    if (target == "//a:c_test") {
      return Cases{{"C.Other", other.empty() ? "OK" : end}};
    }
    return Cases{{"S.New", end}, {"S.Old", "OK"}};
  };
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  other = "catches it too";
  ASSERT_OK_AND_ASSIGN(std::vector<Unproven> unproven, Find());
  ASSERT_THAT(unproven, SizeIs(1));
  EXPECT_THAT(unproven[0].others, ElementsAre("C.Other"));
}

TEST_F(FindUnprovenTest, SaysThatTheCaseDoesNotCatchWhatIsNamed) {
  Name("S.New");
  EndWithIt({{"S.New", "OK"}, {"S.Old", "OK"}});
  ASSERT_OK_AND_ASSIGN(std::vector<Unproven> unproven, Find());
  ASSERT_THAT(unproven, SizeIs(1));
  EXPECT_EQ(unproven[0].untrue,
            "does not fail with the mistake that its Catches line names in "
            "a/b.cc");
  EXPECT_THAT(said_, Contains("S.New does not fail with the mistake that its "
                              "Catches line names in a/b.cc"));
}

// It runs without the mistake, so something kept it from running: nobody can
// say what it would have done.
TEST_F(FindUnprovenTest, ACaseThatDidNotRunWithItsNamedMistakeIsNoVerdict) {
  Name("S.New");
  EndWithIt({{"S.Old", "FAILED"}});
  EXPECT_THAT(Find(), StatusIs(absl::StatusCode::kFailedPrecondition,
                               HasSubstr("S.New did not run in //a:b_test")));
  EXPECT_THAT(said_, Not(Contains(HasSubstr("does not fail"))));
  EXPECT_THAT(ReadFileToString(absl::StrCat(tree_, "/a/b.cc")),
              ::absl_testing::IsOkAndHolds(kCode));
}

TEST_F(FindUnprovenTest, TriesNoMistakeOfACaseThatIsNotNew) {
  Name("S.Gone");
  // S.New, which no line speaks for, and the line itself.
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(
                          ElementsAre(Field(&Unproven::test, "S.New"),
                                      Field(&Unproven::test, "S.Gone"))));
  // A run of the mistake that is named has none of those that are planted.
  EXPECT_THAT(tools_.commands, Not(Contains(HasSubstr("NUMBERS=,, "))));
}

TEST_F(FindUnprovenTest, AMistakeThatCannotBeTriedIsAnError) {
  // With the mistake, the test leaves no log.
  Name("S.New");
  EndWithIt({});
  EXPECT_THAT(Find(), StatusIs(absl::StatusCode::kInternal,
                               HasSubstr("S.New names left no log of //a:b")));
  Name("S.New", "a/none.cc");
  EXPECT_THAT(Find(), StatusIs(absl::StatusCode::kNotFound));
  Name("S.New", "a/b.h");
  Write("a/b.h", "");
  EXPECT_THAT(Find(), StatusIs(absl::StatusCode::kInvalidArgument,
                               HasSubstr("does not have")));
  // S.New alone would fail, whatever it repeats.
  for (std::string_view test :
       {"a/b_test.cc", "a/b_test.bzl", "a/b_test.c", "a/b_test.S"}) {
    Name("S.New", test);
    EXPECT_THAT(
        Find(),
        StatusIs(absl::StatusCode::kInvalidArgument,
                 HasSubstr(absl::StrCat("a mistake in ", test, ", which"))));
  }
}

// A line that no run tries is a claim that nothing checks.
TEST_F(FindUnprovenTest, RefusesACatchesLineThatNoRunTries) {
  auto untried = [](std::string_view test, std::string_view why) {
    return AllOf(Field(&Unproven::test, test), Field(&Unproven::untried, why));
  };
  constexpr std::string_view kNotNew =
      "no case of that name is new; fix: name a new case in the line, or "
      "leave the line out";
  // One that is not new.
  Name("S.Old");
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(
                          Contains(untried("S.Old", kNotNew))));
  // No case is new.
  Answer("git show", {.output = "TEST(S, New) {}\nTEST(S, Old) {}\n"
                                "TEST(S, Moved) {}\n"});
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(
                          ElementsAre(untried("S.Old", kNotNew))));
}

TEST_F(FindUnprovenTest, RefusesACatchesLineOfATestThatUsesNoCode) {
  // A line that pins the kernel does not let a named one pass.
  Answer("git log",
         {.output = "a: b\n\nCatches: S.New pins the kernel's "
                    "`fs/x.c:f` (Linux v6.8)\n"
                    "Catches: S.New in a/b.cc: `F(bool a)` becomes `F(bool)`; "
                    "kind: none: x\n"});
  Answer("kind('source file'", {.output = "//a:b_test.cc\n"});
  EXPECT_THAT(
      Find(),
      ::absl_testing::IsOkAndHolds(ElementsAre(AllOf(
          Field(&Unproven::test, "S.New"),
          Field(&Unproven::untried,
                "//a:b_test uses no code directly; fix: have the test use "
                "the code of the line directly, or leave the line out")))));
}

// Such as one that no unit test has: another machine or a later tree may run
// it.
TEST_F(FindUnprovenTest, SaysThatTheLineOfACaseThatIsNotJudgedIsNotTried) {
  Name("S.New");
  Answer("let all = same_pkg_direct_rdeps(a/b_test.cc) in kind(cc_test, ", {});
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  EXPECT_THAT(said_, Contains("not tried, as its case is not judged: the "
                              "Catches line of S.New in a/b.cc"));
}

// What is gone says nothing of what a new case catches, so its line is tried,
// though nobody judges whether it repeats another.
TEST_F(FindUnprovenTest, TriesTheLineOfACaseThatComesAsOthersGo) {
  Answer("git show f00d:a/b_test.cc", {.output = "TEST(S, Old) {}\n"
                                                 "TEST(S, OldName) {}\n"});
  Name("S.New");
  // Nothing but the line is said of it: no planted mistake fails it.
  EndWithIt({{"S.New", "FAILED"}, {"S.Old", "OK"}});
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  EXPECT_THAT(said_,
              Contains("not judged, as 1 other cases are gone: a/b_test.cc"));
  EXPECT_THAT(said_, Not(Contains(HasSubstr("not tried"))));
  EndWithIt({{"S.New", "OK"}, {"S.Old", "OK"}});
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(ElementsAre(Field(
                          &Unproven::untrue,
                          "does not fail with the mistake that its Catches "
                          "line names in a/b.cc"))));
}

TEST_F(FindUnprovenTest, ALostLogOfAMistakeSaysNothing) {
  // The log is there, from an earlier run.
  tools_.tested = {.exit_code = kRemoteError, .output = Lost("//a:b_test", 1)};
  ASSERT_OK_AND_ASSIGN(std::vector<Unproven> unproven, Find());
  ASSERT_THAT(unproven, SizeIs(1));
  EXPECT_EQ(unproven[0].caught, 0);
}

// The other test's case misses only the last mistake that the new one catches.
TEST_F(FindUnprovenTest, TheOthersTryAllThatTheNewCaseCatches) {
  constexpr int kLines = 60;
  std::string code = Lines("f(1);\n", kLines);
  Write("a/b.cc", code);
  constexpr int kCaught = 100;
  int missed = kCaught;
  tools_.ends = [&](std::string_view target, int run, std::string_view) {
    if (target == "//a:c_test") {
      return Cases{{"C.Other", run == 0 || run == missed ? "OK" : "FAILED"}};
    }
    return Cases{{"S.New", run >= 1 && run <= kCaught ? "FAILED" : "OK"}};
  };
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  missed = kCaught + 1;
  ASSERT_OK_AND_ASSIGN(std::vector<Unproven> unproven, Find());
  ASSERT_THAT(unproven, SizeIs(1));
  EXPECT_THAT(unproven[0].others, ElementsAre("C.Other"));
}

// Ten new cases catch 23 mistakes each, and another one none.
TEST_F(FindUnprovenTest, NoRunOfTheOthersHasMoreMistakesThanAGuestCanTake) {
  constexpr int kLines = 120;
  std::string code = Lines("f(1);\n", kLines);
  Write("a/b.cc", code);
  constexpr int kCases = 10;
  constexpr int kEach = 23;
  std::string tests = "TEST(S, Idle) { Idle(); }\n";
  for (int i = 0; i < kCases; ++i) {
    absl::StrAppend(&tests, "TEST(S, New", i, ") { New(", i, "); }\n");
  }
  Write("a/b_test.cc", tests);
  tools_.ends = [](std::string_view target, int run, std::string_view) {
    if (target == "//a:c_test") {
      return Cases{{"C.Other", run == 0 ? "OK" : "FAILED"}};
    }
    Cases cases = {{"S.Idle", "OK"}};
    for (int i = 0; i < kCases; ++i) {
      bool is_caught = run > i * kEach && run <= (i + 1) * kEach;
      cases[absl::StrCat("S.New", i)] = is_caught ? "FAILED" : "OK";
    }
    return cases;
  };
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(SizeIs(kCases + 1)));
  // 200 of the 230 and then the others, each time with a run without one.
  for (std::string_view runs : {"=201 ", "=31 "}) {
    EXPECT_THAT(tools_.commands,
                Contains(AllOf(HasSubstr(absl::StrCat("--runs_per_test", runs)),
                               testing::EndsWith(" -- //a:c_test"))));
  }
}

class FindProofTest : public FindUnprovenTest {
 protected:
  // The new case alone catches the mistakes 1 and 2. A proof has both.
  void SetUp() override {
    FindUnprovenTest::SetUp();
    Answer("kind(planted_proof_test, ", {.output = "//a:p_test_planted\n"});
    tools_.listed = "Proof.p_test has the mistakes: 1 2 4\n";
    ProofEnds([](int run) { return EndOf(run != 0); });
  }

  // How the proof ends in a run. It leaves no log if that is empty.
  void ProofEnds(absl::AnyInvocable<std::string_view(int) const> ends) {
    tools_.ends = [proof = std::move(ends)](std::string_view target, int run,
                                            std::string_view) {
      if (target == "//a:p_test_planted") {
        std::string end(proof(run));
        return end.empty() ? Cases() : Cases{{"Proof.p_test", end}};
      }
      if (target == "//a:c_test") return Cases{{"C.Other", "OK"}};
      return Cases{{"S.Old", "OK"},
                   {"S.New", run == 1 || run == 2 ? "FAILED" : "OK"}};
    };
  }
};

TEST_F(FindProofTest, NamesTheProofThatFindsAllThatTheNewCaseCatches) {
  ASSERT_OK_AND_ASSIGN(std::vector<Unproven> unproven, Find());
  ASSERT_THAT(unproven, SizeIs(1));
  EXPECT_THAT(unproven[0].others, ElementsAre("Proof.p_test"));
  EXPECT_EQ(unproven[0].caught, 2);
  EXPECT_THAT(tools_.commands,
              Contains(AllOf(HasSubstr(" --runs_per_test=3 "),
                             HasSubstr(" --test_timeout=600 "),
                             HasSubstr(" --test_arg=--planted_numbers=,1,2, "),
                             testing::EndsWith(" -- //a:p_test_planted"))));
}

TEST_F(FindProofTest, AProofThatHoldsWithAMistakeDoesNotCoverTheCase) {
  // One that does not end may hold too, and only take longer. Without a log
  // comes first, as each other end leaves one.
  for (std::string_view end : {"", "RUN", "OK"}) {
    said_.clear();
    ProofEnds([=](int run) { return run == 2 ? end : EndOf(run != 0); });
    EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
    size_t said = end == "OK" ? 0 : 1;
    EXPECT_THAT(said_, Contains("taken as not finding a mistake with which it "
                                "does not end: //a:p_test_planted")
                           .Times(said));
  }
}

TEST_F(FindProofTest, AProofThatLacksAMistakeIsNotRun) {
  tools_.listed = "Proof.p_test has the mistakes: 1 4\n";
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  EXPECT_THAT(
      tools_.commands,
      Not(Contains(AllOf(HasSubstr(" --runs_per_test="),
                         testing::EndsWith(" -- //a:p_test_planted")))));
}

// The second proof misses a mistake of the first build, so that it is not run
// with those of the next, nor with the one that the author names.
TEST_F(FindProofTest, AProofThatHasMissedAMistakeIsNotRunAgain) {
  Name("S.New");
  constexpr int kLines = 250;
  std::string code = absl::StrCat("int F(bool a);\n", Lines("f(1);\n", kLines));
  Write("a/b.cc", code);
  Answer("kind(planted_proof_test, ",
         {.output = "//a:p_test_planted\n//a:q_test_planted\n"});
  tools_.listed =
      "Proof.p_test has the mistakes: 1\nProof.q_test has the mistakes: 1\n";
  tools_.ends = [](std::string_view target, int run, std::string_view with) {
    bool is_on = run == 1 || absl::StrContains(with, "F(bool)");
    std::string end = is_on ? "FAILED" : "OK";
    if (target == "//a:p_test_planted") return Cases{{"Proof.p_test", end}};
    if (target == "//a:q_test_planted") return Cases{{"Proof.q_test", "OK"}};
    if (target == "//a:c_test") return Cases{{"C.Other", "OK"}};
    return Cases{{"S.New", end}};
  };
  ASSERT_OK_AND_ASSIGN(std::vector<Unproven> unproven, Find());
  ASSERT_THAT(unproven, SizeIs(1));
  EXPECT_THAT(unproven[0].others, ElementsAre("Proof.p_test"));
  auto runs_of = [&](std::string_view end) {
    return absl::c_count_if(tools_.commands, [&](std::string_view command) {
      return absl::StrContains(command, " --runs_per_test=") &&
             command.ends_with(end);
    });
  };
  EXPECT_EQ(runs_of(" -- //a:p_test_planted //a:q_test_planted"), 1);
  EXPECT_EQ(runs_of(" -- //a:p_test_planted"), 2);
}

TEST_F(FindProofTest, AFailedCommandIsTheResult) {
  Name("S.New");
  tools_.ends = [by_default = std::move(tools_.ends)](
                    std::string_view target, int run, std::string_view code) {
    if (!absl::StrContains(code, "F(bool)")) {
      return by_default(target, run, code);
    }
    if (target == "//a:p_test_planted") {
      return Cases{{"Proof.p_test", "FAILED"}};
    }
    return Cases{{"S.New", "FAILED"}, {"S.Old", "OK"}};
  };
  ExpectEachFailureIsTheResult();
}

// The labels of `count` proofs with that name, one on each line.
std::string Proofs(std::string_view name, int count) {
  std::string labels;
  for (int i = 0; i < count; ++i) {
    absl::StrAppendFormat(&labels, "//a:%s_%02d_test_planted\n", name, i);
  }
  return labels;
}

TEST_F(FindProofTest, OnlyTheNearestProofsAreCompared) {
  constexpr int kTooMany = 30;
  Answer("set(//a:b.cc), 4))", {});
  Answer("set(//a:b.cc), 6))", {.output = Proofs("far", kTooMany)});
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(SizeIs(1)));
  EXPECT_THAT(tools_.commands,
              Contains(AllOf(HasSubstr("planted_list=1"),
                             HasSubstr(" --norun_validations "),
                             testing::EndsWith(" -- //a:p_test_planted"))));
}

TEST_F(FindProofTest, OfTooManyThoseWithTheNameOfTheFileComeFirst) {
  constexpr int kEach = 8;
  // The file is b.cc.
  Answer("kind(planted_proof_test, ",
         {.output = absl::StrCat(Proofs("far", kEach), Proofs("of_b", kEach),
                                 Proofs("zoo", kEach))});
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  EXPECT_THAT(said_, Contains("not compared, as they are too many: 12 proofs"));
  auto list = absl::c_find_if(tools_.commands, [](std::string_view command) {
    return absl::StrContains(command, "planted_list=1");
  });
  ASSERT_NE(list, tools_.commands.end());
  auto count = [&](std::string_view name) {
    std::vector<std::string> parts = absl::StrSplit(*list, name);
    return parts.size() - 1;
  };
  EXPECT_EQ(count("//a:of_b_"), kEach);
  EXPECT_EQ(count("//a:far_"), 2);
  EXPECT_EQ(count("//a:zoo_"), 2);
}

TEST_F(FindProofTest, AProofThatCannotBeMadeOrDoesNotEndIsNotCompared) {
  ProofEnds([](int) { return std::string_view(); });
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  EXPECT_THAT(said_, Contains("not compared, as it does not end: "
                              "//a:p_test_planted"));
  tools_.listed = "";
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  EXPECT_THAT(said_, Contains("not compared, as it cannot be made: "
                              "//a:p_test_planted"));
}

TEST_F(FindProofTest, AListOfProofsWithoutAResultIsNoVerdict) {
  tools_.listed = "//a:p_test_planted    TIMEOUT in 60.0s\n";
  EXPECT_THAT(
      Find(),
      StatusIs(absl::StatusCode::kFailedPrecondition,
               HasSubstr("gave no result: //a:p_test_planted (TIMEOUT)")));
  // One that does not build, or fails, cannot be made with the mistakes.
  for (std::string_view status : {"FAILED TO BUILD", "FAILED in 1.0s"}) {
    tools_.listed = absl::StrCat("//a:p_test_planted    ", status, "\n");
    EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty())) << status;
  }
  tools_.listed_exit_code = kRemoteError;
  EXPECT_THAT(Find(), StatusIs(absl::StatusCode::kInternal,
                               HasSubstr("cannot list the mistakes")));
}

TEST_F(FindProofTest, AMistakeThatTheAuthorNamesDecidesForAProofToo) {
  Name("S.New");
  std::string with_it = "OK";
  tools_.ends = [&, by_default = std::move(tools_.ends)](
                    std::string_view target, int run, std::string_view code) {
    if (!absl::StrContains(code, "F(bool)")) {
      return by_default(target, run, code);
    }
    if (target == "//a:p_test_planted") {
      return Cases{{"Proof.p_test", with_it}};
    }
    return Cases{{"S.New", "FAILED"}, {"S.Old", "OK"}};
  };
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  with_it = "RUN";
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  with_it = "FAILED";
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(SizeIs(1)));
}

TEST_F(FindUnprovenTest, WithoutALogOfNoMistakeThereIsAnError) {
  constexpr int kRuns = 6;
  auto by_default = std::move(tools_.ends);
  tools_.ends = [](std::string_view target, int run, std::string_view) {
    return target == "//a:c_test"
               ? Cases()
               : Cases{{"S.New", run == 1 ? "FAILED" : "OK"}};
  };
  EXPECT_THAT(Find(), StatusIs(absl::StatusCode::kInternal,
                               HasSubstr("left no log of //a:c_test")));
  tools_.ends = std::move(by_default);
  tools_.tested = {.exit_code = kRemoteError,
                   .output = Lost("//a:b_test", kRuns)};
  EXPECT_THAT(Find(), StatusIs(absl::StatusCode::kFailedPrecondition,
                               HasSubstr("//a:b_test crashed with no mistake "
                                         "on: (Exit 34)")));
}

TEST_F(FindUnprovenTest, ACrashThatStopsTheOtherRunsIsLeftOut) {
  tools_.crashes = [](std::string_view, int, int mistake) {
    return mistake == 2;
  };
  ASSERT_OK_AND_ASSIGN(std::vector<Unproven> unproven, Find());
  ASSERT_THAT(unproven, SizeIs(1));
  EXPECT_THAT(unproven[0].others, ElementsAre("S.Old"));
  EXPECT_THAT(tools_.commands,
              Contains(HasSubstr(" --test_env=PLANTED_NUMBERS=,1,0,3,4,5, ")));
  // It is no mistake that crashes the first run each time.
  tools_.crashes = [](std::string_view, int run, int) { return run == 1; };
  EXPECT_THAT(
      Find(),
      StatusIs(absl::StatusCode::kFailedPrecondition,
               HasSubstr("could not say: //a:b_test crashed with no mistake "
                         "on: (Exit 34): Remote Execution Failure: "
                         "Unavailable: command was terminated by SIGSEGV")));
}

TEST_F(FindUnprovenTest, ACrashOfOneTestLeavesTheMistakeToTheOthers) {
  Answer("same_pkg_direct_rdeps(set(//a:b.cc))), 1)",
         {.output = "//a:b_test\n//a:c_test\n//a:d_test\n"});
  Answer("tests(//...)", {.output = "//a:b_test\n//a:c_test\n//a:d_test\n"});
  tools_.ends = [](std::string_view target, int run, std::string_view) {
    if (target == "//a:c_test") return Cases{{"C.Other", "OK"}};
    if (target == "//a:d_test") return Cases{{"D.Other", "OK"}};
    return Cases{{"S.New", run == 1 ? "FAILED" : "OK"},
                 {"S.Old", run == 1 ? "FAILED" : "OK"}};
  };
  tools_.crashes = [](std::string_view target, int, int mistake) {
    return target == "//a:c_test" && mistake == 1;
  };
  ASSERT_OK_AND_ASSIGN(std::vector<Unproven> unproven, Find());
  ASSERT_THAT(unproven, SizeIs(1));
  // Nobody knows whether C.Other would miss it, and D.Other does.
  EXPECT_THAT(unproven[0].others, ElementsAre("C.Other", "S.Old"));
}

// A mistake that ends the program in one case hides what it does to those after
// it, which run again without that case.
class CrashTest : public FindUnprovenTest {
 protected:
  void SetUp() override {
    FindUnprovenTest::SetUp();
    Write("a/b_test.cc", "TEST(S, Old) { Old(); }\nTEST(S, New) { New(); }\n");
    tools_.ends = [this](std::string_view target, int mistake,
                         std::string_view code) {
      bool has_named = absl::StrContains(code, "F(bool)");
      auto *ends = &own_;
      if (target == "//a:c_test") ends = &others_;
      if (target == "//a:p_test_planted") ends = &proofs_;
      auto found = ends->find(has_named ? kNamed : mistake);
      return found == ends->end() ? ends->at(0) : found->second;
    };
  }

  static constexpr int kNamed = -1;
  // How the cases end, by the mistake that is on.
  absl::btree_map<int, Cases> own_ = {{0, {{"S.New", "OK"}, {"S.Old", "OK"}}}};
  absl::btree_map<int, Cases> others_ = {{0, {{"C.Other", "OK"}}}};
  absl::btree_map<int, Cases> proofs_ = {{0, {{"Proof.p_test", "OK"}}}};
};

TEST_F(CrashTest, ACaseAfterItThatPassesIsNoRepetition) {
  own_[1] = {{"S.New", "CRASH"}, {"S.Old", "OK"}};
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  EXPECT_THAT(said_,
              Contains("run again with 1 of the mistakes, as the program ended "
                       "before them: S.Old"));
  ExpectEachFailureIsTheResult();
  tools_.fails_at = 0;
  own_[1]["S.Old"] = "FAILED";
  ASSERT_OK_AND_ASSIGN(std::vector<Unproven> unproven, Find());
  ASSERT_THAT(unproven, SizeIs(1));
  EXPECT_THAT(unproven[0].others, ElementsAre("S.Old"));
}

TEST_F(CrashTest, EachCaseThatEndsTheProgramIsLeftOutInTurn) {
  own_[0] = {{"S.New", "OK"}, {"S.Old", "OK"}, {"S.Other", "OK"}};
  own_[1] = {{"S.New", "CRASH"}, {"S.Old", "CRASH"}, {"S.Other", "OK"}};
  ASSERT_OK_AND_ASSIGN(std::vector<Unproven> unproven, Find());
  ASSERT_THAT(unproven, SizeIs(1));
  EXPECT_THAT(unproven[0].others, ElementsAre("S.Old"));
}

TEST_F(CrashTest, TheNewCaseCatchesAMistakeThatEndsAnotherCase) {
  own_[0] = {{"S.Before", "OK"}, {"S.New", "OK"}, {"S.Old", "OK"}};
  own_[1] = {{"S.Before", "CRASH"}, {"S.New", "FAILED"}, {"S.Old", "OK"}};
  own_[2] = {{"S.Before", "OK"}, {"S.New", "FAILED"}, {"S.Old", "FAILED"}};
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  // Without another catch it is alone in its test, and not among the others.
  own_[2]["S.Old"] = "OK";
  others_[2] = {{"C.Other", "FAILED"}};
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
}

// Such as a check that fails in what sets up all cases.
TEST_F(CrashTest, AProgramThatEndsBeforeItsCasesSaysNothingOfThem) {
  Cases exits = {{"[==========] Running", "EXIT"}};
  own_[1] = exits;
  ASSERT_OK_AND_ASSIGN(std::vector<Unproven> unproven, Find());
  ASSERT_THAT(unproven, SizeIs(1));
  EXPECT_THAT(unproven[0].others, ElementsAre("S.Old"));
  Name("S.New");
  own_[kNamed] = exits;
  EXPECT_THAT(Find(), StatusIs(absl::StatusCode::kFailedPrecondition,
                               HasSubstr("S.New did not run in //a:b_test")));
}

// Each of two tests ends so with the mistake with which the other one's case
// runs.
TEST_F(CrashTest, AProgramThatEndsSoIsJudgedByItself) {
  Write("a/b_test.cc",
        "TEST(S, New) { New(); }\nTEST(S, Newer) { Newer(); }\n");
  constexpr std::string_view kTests = "//a:b_test\n//a:c_test\n//a:d_test\n";
  Answer("same_pkg_direct_rdeps(set(//a:b.cc))), 1)",
         {.output = std::string(kTests)});
  Answer("tests(//...)", {.output = std::string(kTests)});
  tools_.ends = [](std::string_view target, int mistake, std::string_view) {
    Cases exits = {{"[==========] Running", "EXIT"}};
    if (target == "//a:c_test") {
      return mistake == 1 ? exits : Cases{{"C.Other", "OK"}};
    }
    if (target == "//a:d_test") {
      return mistake == 2 ? exits : Cases{{"D.Other", "OK"}};
    }
    return Cases{{"S.New", std::string(EndOf(mistake == 1))},
                 {"S.Newer", std::string(EndOf(mistake == 2))}};
  };
  ASSERT_OK_AND_ASSIGN(std::vector<Unproven> unproven, Find());
  ASSERT_THAT(unproven, SizeIs(2));
  EXPECT_THAT(unproven[0].others, ElementsAre("C.Other"));
  EXPECT_THAT(unproven[1].others, ElementsAre("D.Other"));
}

TEST_F(CrashTest, ACaseThatFailsAnywayDoesNotRunAgain) {
  own_[0]["S.Old"] = "FAILED";
  own_[1] = {{"S.New", "CRASH"}, {"S.Old", "OK"}};
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  EXPECT_THAT(said_, Not(Contains(HasSubstr("run again"))));
}

// Both runs are then of no mistake.
TEST_F(CrashTest, ACrashWithNoMistakePlantedHidesNothing) {
  Write("a/b.cc", "int F(bool a);\n");
  own_[1] = {{"S.New", "CRASH"}, {"S.Old", "OK"}};
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(SizeIs(1)));
  EXPECT_THAT(said_, Not(Contains(HasSubstr("run again"))));
}

TEST_F(CrashTest, WhatComesAfterAHangDoesNotRunAgain) {
  own_[1] = {{"-- Test timed out at noon --", ""}, {"S.New", "RUN"}};
  EXPECT_THAT(Find(), StatusIs(absl::StatusCode::kFailedPrecondition,
                               HasSubstr("a hang guard stopped runs")));
  EXPECT_THAT(said_, Not(Contains(HasSubstr("run again"))));
}

// There are 239: the first statement of the file has none that drops it.
TEST_F(CrashTest, NoMoreMistakesThanAGuestCanTakeRunAgainAtOnce) {
  constexpr int kLines = 120;
  Write("a/b.cc", Lines("f(1);\n", kLines));
  for (int mistake = 1; mistake <= 2 * kLines; ++mistake) {
    own_[mistake] = {{"S.New", "CRASH"}, {"S.Old", "OK"}, {"S.Older", "OK"}};
  }
  own_[0]["S.Older"] = "OK";
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  for (std::string_view runs : {"=201 ", "=40 "}) {
    EXPECT_THAT(tools_.commands,
                Contains(AllOf(HasSubstr(absl::StrCat("--runs_per_test", runs)),
                               HasSubstr(" --test_filter=S.Old:"))));
  }
}

TEST_F(CrashTest, AProofThatLacksAMistakeThatWasHiddenIsNoRepetition) {
  Answer("kind(planted_proof_test, ", {.output = "//a:p_test_planted\n"});
  tools_.listed = "Proof.p_test has the mistakes: 1\n";
  proofs_[1] = {{"Proof.p_test", "FAILED"}};
  own_[0] = {{"S.Before", "OK"}, {"S.New", "OK"}};
  own_[1] = {{"S.Before", "OK"}, {"S.New", "FAILED"}};
  own_[2] = {{"S.Before", "CRASH"}, {"S.New", "FAILED"}};
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  ExpectEachFailureIsTheResult();
  tools_.fails_at = 0;
  own_[2]["S.New"] = "OK";
  ASSERT_OK_AND_ASSIGN(std::vector<Unproven> unproven, Find());
  ASSERT_THAT(unproven, SizeIs(1));
  EXPECT_THAT(unproven[0].others, ElementsAre("Proof.p_test"));
}

TEST_F(CrashTest, ACaseOfAnotherTestThatPassesIsNoRepetition) {
  own_[1] = {{"S.New", "FAILED"}, {"S.Old", "OK"}};
  others_ = {{0, {{"C.A", "OK"}, {"C.B", "OK"}}},
             {1, {{"C.A", "CRASH"}, {"C.B", "OK"}}}};
  ASSERT_OK_AND_ASSIGN(std::vector<Unproven> unproven, Find());
  ASSERT_THAT(unproven, SizeIs(1));
  EXPECT_THAT(unproven[0].others, ElementsAre("C.A"));
}

TEST_F(CrashTest, ACrashThatBuildBuddyKeepsSaysNothingOfTheCase) {
  Cases crash = {{"S.New", "CRASH"}, {"S.Old", "OK"}};
  own_[1] = crash;
  own_[2] = crash;
  tools_.crashes = [this](std::string_view, int, int mistake) {
    return mistake == 1 &&
           absl::StrContains(tools_.commands.back(), " --test_filter=S.Old:");
  };
  // The other mistake still says it, with the same cases.
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  EXPECT_THAT(tools_.commands,
              Contains(AllOf(HasSubstr(" --test_env=PLANTED_NUMBERS=,0,2, "),
                             HasSubstr(" --test_filter=S.Old:"))));
}

TEST_F(CrashTest, TheCasesAfterItRunWithTheNamedMistakeToo) {
  Name("S.New");
  own_[kNamed] = {{"S.New", "CRASH"}, {"S.Old", "OK"}};
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  ExpectEachFailureIsTheResult();
  tools_.fails_at = 0;
  own_[kNamed]["S.Old"] = "FAILED";
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(SizeIs(1)));
  // Nothing says what it does.
  own_[kNamed] = {{"S.New", "CRASH"}};
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(SizeIs(1)));
  // One before it hides the case of the line.
  own_[0] = {{"S.Before", "OK"}, {"S.New", "OK"}, {"S.Old", "OK"}};
  own_[kNamed] = {{"S.Before", "CRASH"}, {"S.New", "OK"}, {"S.Old", "OK"}};
  ASSERT_OK_AND_ASSIGN(std::vector<Unproven> unproven, Find());
  ASSERT_THAT(unproven, SizeIs(1));
  EXPECT_THAT(unproven[0].untrue, HasSubstr("does not fail with the mistake"));
}

TEST_F(FindUnprovenTest, TheLogsOfATestThatDidNotBuildAreOld) {
  tools_.tested = {.exit_code = kRemoteError,
                   .output = absl::StrCat(
                       Lost("//a:b_test", 1),
                       "ERROR: a/BUILD:2:1: Compiling a/b.cc failed: no\n")};
  EXPECT_THAT(Find(), StatusIs(absl::StatusCode::kInternal,
                               HasSubstr("the tests did not run: ")));
}

// A case that with no mistake planted fails, is skipped or is not there.
auto WithoutAVerdict(const Cases &without) {
  return [=](std::string_view target, int run, std::string_view code) {
    if (absl::StrContains(code, "F(bool)")) {
      return Cases{{"S.New", "FAILED"}, {"S.Old", "OK"}, {"S.Moved", "OK"}};
    }
    if (target != "//a:b_test") return Cases{{"S.Old", "OK"}};
    return run == 0 ? without : Cases{{"S.Old", "OK"}, {"S.New", "FAILED"}};
  };
}

// Each Catches line that pins a function of the kernel is said, and only a case
// that caught none of the planted mistakes passes for its line.
class KernelFactTest : public FindUnprovenTest {
 protected:
  static constexpr std::string_view kSaid =
      "a reviewer must judge this Catches line: S.New pins the kernel's "
      "`fs/open.c:filp_close` (Linux v6.18)";

  void SetUp() override {
    FindUnprovenTest::SetUp();
    Answer("git log", {.output = "a: b\n\nCatches: S.New pins the kernel's\n"
                                 "  `fs/open.c:filp_close` (Linux v6.18)\n"});
  }
};

TEST_F(KernelFactTest, ACaseThatCatchesNothingPassesForItsLineAlone) {
  Write("a/b_test.cc",
        "TEST(S, Old) { Old(); }\nTEST(S, Moved) { Moved(); }\n"
        "TEST(S, New) { New(); }\nTEST(S, Unnamed) { Unnamed(); }\n");
  tools_.ends = [](std::string_view target, int run, std::string_view) {
    if (target == "//a:c_test") return Cases{{"C.Other", "OK"}};
    return Cases{{"S.Old", run == 1 ? "FAILED" : "OK"},
                 {"S.New", "OK"},
                 {"S.Unnamed", "OK"}};
  };
  ASSERT_OK_AND_ASSIGN(std::vector<Unproven> unproven, Find());
  ASSERT_THAT(unproven, SizeIs(1));
  EXPECT_EQ(unproven[0].test, "S.Unnamed");
  EXPECT_THAT(said_, Contains(std::string(kSaid)));
}

// It tests this code then, and another case does what it does.
TEST_F(KernelFactTest, ACaseThatCatchesSomethingIsStillRefused) {
  ASSERT_OK_AND_ASSIGN(std::vector<Unproven> unproven, Find());
  ASSERT_THAT(unproven, SizeIs(1));
  EXPECT_EQ(unproven[0].test, "S.New");
  EXPECT_THAT(said_, Contains(std::string(kSaid)));
}

// A case that fails has caught none either.
TEST_F(KernelFactTest, ACaseThatFailsWithNoMistakeIsStillRefused) {
  Answer("rdeps(//..., kind('cc_library'", {.output = "//a:b_test\n"});
  tools_.ends = WithoutAVerdict({{"S.Old", "OK"}, {"S.New", "FAILED"}});
  ASSERT_OK_AND_ASSIGN(std::vector<Unproven> unproven, Find());
  ASSERT_THAT(unproven, SizeIs(1));
  EXPECT_TRUE(unproven[0].unseen);
}

// The line of the kernel says nothing of the other line of the case.
TEST_F(KernelFactTest, ACaseWithAnUntrueLineIsStillRefused) {
  Answer("git log",
         {.output = "a: b\n\nCatches: S.New pins the kernel's\n"
                    "  `fs/open.c:filp_close` (Linux v6.18)\n"
                    "Catches: S.New in a/b.cc: `F(bool a)` becomes `F(bool)`; "
                    "kind: none: x\n"});
  tools_.ends = [](std::string_view target, int, std::string_view) {
    if (target == "//a:c_test") return Cases{{"C.Other", "OK"}};
    return Cases{{"S.Old", "OK"}, {"S.New", "OK"}};
  };
  ASSERT_OK_AND_ASSIGN(std::vector<Unproven> unproven, Find());
  ASSERT_THAT(unproven, SizeIs(1));
  EXPECT_THAT(unproven[0].untrue, HasSubstr("does not fail"));
}

// What the line says is known of S.New then: it came to its end with each
// mistake.
TEST_F(KernelFactTest, ACaseWhoseNeighbourHangsAfterItPassesForItsLine) {
  // With the first mistake, S.Old, which runs after it, has no end.
  tools_.ends = [](std::string_view target, int run, std::string_view) {
    if (target == "//a:c_test") return Cases{{"C.Other", "OK"}};
    if (run != 1) return Cases{{"S.New", "OK"}, {"S.Old", "OK"}};
    return Cases{{"-- Test timed out at noon --", ""},
                 {"S.New", "OK"},
                 {"S.Old", "RUN"}};
  };
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
}

// It may catch the mistake with which it hangs, and then another case may too.
TEST_F(KernelFactTest, ACaseThatHangsItselfIsNoVerdictForItsLine) {
  tools_.ends = [](std::string_view target, int run, std::string_view) {
    if (target == "//a:c_test") return Cases{{"C.Other", "OK"}};
    if (run != 1) return Cases{{"S.New", "OK"}, {"S.Old", "OK"}};
    return Cases{{"-- Test timed out at noon --", ""}, {"S.New", "RUN"}};
  };
  EXPECT_THAT(Find(), StatusIs(absl::StatusCode::kFailedPrecondition,
                               HasSubstr("these may repeat a check: S.New")));
}

TEST_F(KernelFactTest, SaysWhichOtherCasesPinTheSameFunction) {
  Answer("git log",
         {.output = "a: b\n\n"
                    "Catches: S.New pins the kernel's `fs/a.c:f` (Linux v6.18)\n"
                    "Catches: S.Old pins the kernel's `fs/a.c:g` (Linux v6.18)\n"
                    "Catches: S.Moved pins the kernel's `fs/a.c:f` (Linux "
                    "v6.19)\n"});
  ASSERT_THAT(Find(), IsOk());
  constexpr std::string_view kJudge =
      "a reviewer must judge this Catches line: ";
  EXPECT_THAT(
      said_,
      testing::IsSupersetOf(
          {absl::StrCat(kJudge, "S.New pins the kernel's `fs/a.c:f` (Linux "
                                "v6.18), also pinned by S.Moved"),
           absl::StrCat(kJudge,
                        "S.Old pins the kernel's `fs/a.c:g` (Linux v6.18)"),
           absl::StrCat(kJudge, "S.Moved pins the kernel's `fs/a.c:f` (Linux "
                                "v6.19), also pinned by S.New")}));
}

// A test that kernel_facts_test made reaches the kernel through helpers, so
// what a pinned case catches in them says nothing of what it claims. a/b.cc is
// code of the product, with the mistakes 1 to 5, and a/fact.cc a helper, with
// those from 6 on.
class HelperPinTest : public KernelFactTest {
 protected:
  static constexpr int kOfTheProduct = 1;
  static constexpr int kOfTheHelper = 6;

  void SetUp() override {
    KernelFactTest::SetUp();
    Write("a/fact.cc", kCode);
    Answer("git diff --name-only",
           {.output = "a/b.cc\na/b_test.cc\na/fact.cc\na/gone_test.cc\n"});
    Answer("kind('source file', deps(//a:b_test, 2))",
           {.output = "//a:b.cc\n//a:b.h\n//a:b_test.cc\n//a:fact.cc\n"});
    Answer("same_pkg_direct_rdeps(set(//a:b.cc //a:fact.cc)))",
           {.output = "//a:b_test\n//a:c_test\n"});
    Answer("set(//a:b.cc //a:fact.cc), ", {});
    Answer("attr(testonly, 1, $libs)", {.output = "//a:fact.cc\n"});
    Answer("attr(generator_function, ", {.output = "//a:b_test\n"});
    Catches(kOfTheHelper);
  }

  // S.New and S.Old fail with the mistake `number`, and with no other.
  void Catches(int number) {
    tools_.ends = [number](std::string_view target, int run, std::string_view) {
      if (target == "//a:c_test") return Cases{{"C.Other", "OK"}};
      std::string end = run == number ? "FAILED" : "OK";
      return Cases{{"S.New", end}, {"S.Old", end}};
    };
  }

  // The run of the mistake `number` ends in S.New, by a hang guard.
  void Hangs(int number) {
    tools_.ends = [number](std::string_view target, int run, std::string_view) {
      if (target == "//a:c_test") return Cases{{"C.Other", "OK"}};
      if (run != number) return Cases{{"S.New", "OK"}, {"S.Old", "OK"}};
      return Cases{{"-- Test timed out at noon --", ""}, {"S.New", "RUN"}};
    };
  }
};

TEST_F(HelperPinTest, ACaseThatCatchesOnlyInHelpersPassesForItsLine) {
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  EXPECT_THAT(said_, Contains("mistakes planted: 10"));
  EXPECT_THAT(tools_.commands,
              Contains(HasSubstr("attr(generator_function, "
                                 "'^kernel_facts_test$', //a:b_test)")));
  // Without knowing which files are helpers, there is no verdict.
  Answer("attr(testonly, 1, $libs)", {.exit_code = 1});
  EXPECT_THAT(Find(), Not(IsOk()));
}

TEST_F(HelperPinTest, OfATestThatTheMacroDidNotMakeItIsRefused) {
  Answer("attr(generator_function, ", {});
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(
                          ElementsAre(Field(&Unproven::test, "S.New"))));
}

TEST_F(HelperPinTest, ACaseThatCatchesInTheProductIsRefused) {
  Catches(kOfTheProduct);
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(
                          ElementsAre(Field(&Unproven::test, "S.New"))));
}

// What hung it in a helper is a catch in that helper at most.
TEST_F(HelperPinTest, AHangInAHelperIsNoBarToItsLine) {
  Hangs(kOfTheHelper);
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  Hangs(kOfTheProduct);
  EXPECT_THAT(Find(), StatusIs(absl::StatusCode::kFailedPrecondition,
                               HasSubstr("these may repeat a check: S.New")));
}

TEST_F(FindUnprovenTest, ACaseThatNoPlantedMistakeSaysAnythingOfIsRefused) {
  // There is no other test, whose cases could have missed what it catches.
  Answer("rdeps(//..., kind('cc_library'", {.output = "//a:b_test\n"});
  for (const Cases &without :
       {Cases{{"S.Old", "OK"}}, Cases{{"S.Old", "OK"}, {"S.New", "FAILED"}}}) {
    tools_.ends = WithoutAVerdict(without);
    tools_.built.clear();
    ASSERT_OK_AND_ASSIGN(std::vector<Unproven> unproven, Find());
    ASSERT_THAT(unproven, SizeIs(1));
    EXPECT_EQ(unproven[0].test, "S.New");
    EXPECT_TRUE(unproven[0].unseen);
    EXPECT_THAT(tools_.built, SizeIs(1));
  }
}

// A new row of a parameterized test is a new case, which no new name shows.
TEST_F(FindUnprovenTest, SaysHowManyNewRowsItDoesNotJudge) {
  // Suite P has two tests that run; T has its tests in another file.
  auto file = [](std::string_view p, std::string_view more) {
    return absl::StrCat(
        "TEST_P(P, A) {}\nTEST_P(P, B) {}\nTEST_P(P, DISABLED_C) {}\n"
        "INSTANTIATE_TEST_SUITE_P(I, P, testing::",
        p, ");\n", more);
  };
  auto of = [](std::string_view name, std::string_view values) {
    return absl::StrCat("INSTANTIATE_TEST_SUITE_P(", name, ", testing::",
                        values, ");\n");
  };
  Answer("git show f00d:a/b_test.cc",
         {.output = file("Values(1)", absl::StrCat(of("I, Q", "Bool()"),
                                                   of("I, T", "Values(1)"),
                                                   of("I, R",
                                                      "ValuesIn(kAway)")))});
  Write("a/b_test.cc",
        file("Values(1, 2, 3)",
             absl::StrCat(of("J, P", "Values(1)"), of("I, Q", "Bool()"),
                          of("I, T", "Values(1, 2)"), of("I, R", "Bool()"))));
  EXPECT_THAT(Find(), IsOk());
  EXPECT_THAT(
      unjudged_,
      ElementsAre(
          "not judged, as they are new rows of a suite (cases: 4): I/P in "
          "a/b_test.cc",
          "not judged, as they are new rows of a suite (cases: 2): J/P in "
          "a/b_test.cc",
          "not judged, as they are new rows of a suite (cases: 1): I/T in "
          "a/b_test.cc",
          "not judged, as a new row of it cannot be counted: I/R in "
          "a/b_test.cc"));

  Write("a/b_test.cc", file("ValuesIn(Rows())", ""));
  EXPECT_THAT(Find(), IsOk());
  EXPECT_THAT(unjudged_, ElementsAre("not judged, as a new row of it cannot be "
                                     "counted: I/P in a/b_test.cc"));

  // The cases of a new TEST_P are judged by its name.
  Answer("git show f00d:a/b_test.cc", {.output = "TEST(S, Old) { Old(); }\n"});
  EXPECT_THAT(Find(), IsOk());
  EXPECT_THAT(unjudged_, IsEmpty());
}

TEST_F(FindUnprovenTest, ANamedMistakeDecidesOfACaseThatNoPlantedOneCan) {
  tools_.ends = WithoutAVerdict({{"S.Old", "OK"}, {"S.New", "FAILED"}});
  Name("S.New");
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
}

// Such as a test whose target leaves the case out by a filter of its own.
TEST_F(FindUnprovenTest, AnotherTestOfTheFileMayRunTheCase) {
  Answer("let all = same_pkg_direct_rdeps(a/b_test.cc)",
         {.output = "//a:b_test\n//a:d_test\n"});
  Answer("tests(//...)", {.output = "//a:b_test\n//a:c_test\n//a:d_test\n"});
  Answer("kind('source file', deps(//a:d_test, 2))", {.output = "//a:b.cc\n"});
  ASSERT_THAT(MakeDirectory(absl::StrCat(tree_, "/logs/a/d_test")), IsOk());
  tools_.ends = [](std::string_view target, int run, std::string_view) {
    if (target == "//a:d_test") {
      return Cases{{"S.New", run == 1 ? "FAILED" : "OK"}, {"S.Old", "OK"}};
    }
    return Cases{{"S.Old", "OK"}};
  };
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  EXPECT_THAT(unjudged_, IsEmpty());

  // The next one is not asked once the first has judged all.
  tools_.ends = [](std::string_view, int run, std::string_view) {
    return Cases{{"S.New", run == 1 ? "FAILED" : "OK"}, {"S.Old", "OK"}};
  };
  tools_.commands.clear();
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  EXPECT_THAT(tools_.commands,
              Not(Contains(AllOf(HasSubstr("bazel test "),
                                 HasSubstr("//a:d_test")))));
}

TEST_F(FindUnprovenTest, ACatchesLineWhoseMistakeDoesNotCompileIsRefused) {
  Name("S.New");
  tools_.build = [](size_t, std::string_view built) {
    return groundrules::CommandResult{
        .exit_code = absl::StrContains(built, "F(bool)") ? 1 : 0,
        .output = "ERROR: a/BUILD:1:1: Compiling a/b.cc failed\n"
                  "a/b.cc:1:7: error: no name\n"};
  };
  ASSERT_OK_AND_ASSIGN(std::vector<Unproven> unproven, Find());
  ASSERT_THAT(unproven, SizeIs(1));
  EXPECT_EQ(unproven[0].test, "S.New");
  EXPECT_TRUE(unproven[0].does_not_compile);
  EXPECT_EQ(unproven[0].untrue, "a/b.cc:1:7: error: no name");
  EXPECT_THAT(ReadFileToString(absl::StrCat(tree_, "/a/b.cc")),
              ::absl_testing::IsOkAndHolds(kCode));
}

TEST_F(FindUnprovenTest, ABuildThatFailsWithNoErrorOfACompilerIsLeftToTheRun) {
  Name("S.New");
  tools_.build = [](size_t, std::string_view built) {
    return groundrules::CommandResult{
        .exit_code = absl::StrContains(built, "F(bool)") ? 1 : 0,
        .output = "ERROR: a/BUILD:1:1: no such target\n"};
  };
  ASSERT_OK_AND_ASSIGN(std::vector<Unproven> unproven, Find());
  ASSERT_THAT(unproven, SizeIs(1));
  EXPECT_FALSE(unproven[0].does_not_compile);
}

// The first test does not see the new case and passes with the mistake that is
// named; the second shows the case to be alone. The line is untrue all the
// same.
TEST_F(FindUnprovenTest, AnUntrueLineIsRefusedThoughAnotherTestShowsItAlone) {
  Answer("let all = same_pkg_direct_rdeps(a/b_test.cc)",
         {.output = "//a:b_test\n//a:d_test\n"});
  Answer("tests(//...)", {.output = "//a:b_test\n//a:c_test\n//a:d_test\n"});
  Answer("kind('source file', deps(//a:d_test, 2))", {.output = "//a:b.cc\n"});
  ASSERT_THAT(MakeDirectory(absl::StrCat(tree_, "/logs/a/d_test")), IsOk());
  Name("S.New");
  tools_.ends = [](std::string_view target, int run, std::string_view code) {
    if (target == "//a:d_test") {
      return Cases{{"S.New", run == 1 ? "FAILED" : "OK"}, {"S.Old", "OK"}};
    }
    // It fails in the build with the switches alone.
    bool is_switched = absl::StrContains(code, "IsPlanted_");
    return Cases{{"S.New", is_switched && run == 0 ? "FAILED" : "OK"},
                 {"S.Old", "OK"}};
  };
  ASSERT_OK_AND_ASSIGN(std::vector<Unproven> unproven, Find());
  ASSERT_THAT(unproven, SizeIs(1));
  EXPECT_EQ(unproven[0].target, "//a:b_test");
  EXPECT_THAT(unproven[0].untrue, HasSubstr("does not fail"));
}

TEST_F(FindUnprovenTest, AnUntrueLineOfACaseThatIsAloneAlreadyIsRefused) {
  Name("S.New");
  // It alone fails with the first planted mistake, and passes with the one
  // that is named.
  tools_.ends = [](std::string_view target, int run, std::string_view code) {
    if (target == "//a:c_test") return Cases{{"C.Other", "OK"}};
    bool is_switched = absl::StrContains(code, "IsPlanted_");
    return Cases{{"S.New", is_switched && run == 1 ? "FAILED" : "OK"},
                 {"S.Old", "OK"}};
  };
  ASSERT_OK_AND_ASSIGN(std::vector<Unproven> unproven, Find());
  ASSERT_THAT(unproven, SizeIs(1));
  EXPECT_EQ(unproven[0].test, "S.New");
  EXPECT_THAT(unproven[0].untrue, HasSubstr("does not fail"));
}

// What else fails with the mistake that is named takes nothing from a case that
// the planted ones show to be alone.
TEST_F(FindUnprovenTest, ATrueLineLeavesACaseAloneThatIsAloneAlready) {
  // No other test has the code.
  Answer(
      "rdeps(//..., kind('cc_library', "
      "same_pkg_direct_rdeps(set(//a:b.cc))), 1)",
      {.output = "//a:b_test\n"});
  Name("S.New");
  tools_.ends = [](std::string_view, int run, std::string_view code) {
    if (absl::StrContains(code, "F(bool)")) {
      return Cases{{"S.Old", "FAILED"}, {"S.New", "FAILED"}};
    }
    return Cases{{"S.Old", "OK"}, {"S.New", run == 1 ? "FAILED" : "OK"}};
  };
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
}

// A test that leaves the case out says nothing of its line.
TEST_F(FindUnprovenTest, ATestThatLeavesTheCaseOutSaysNothingOfItsLine) {
  Answer("let all = same_pkg_direct_rdeps(a/b_test.cc)",
         {.output = "//a:b_test\n//a:d_test\n"});
  Answer("tests(//...)", {.output = "//a:b_test\n//a:c_test\n//a:d_test\n"});
  Answer("kind('source file', deps(//a:d_test, 2))", {.output = "//a:b.cc\n"});
  ASSERT_THAT(MakeDirectory(absl::StrCat(tree_, "/logs/a/d_test")), IsOk());
  Name("S.New");
  // Both leave no log of the run that asks what each runs, so that both are
  // tried, in the order of their names.
  tools_.ends = [](std::string_view target, int run, std::string_view code) {
    if (code.empty()) return Cases{};
    if (target == "//a:d_test") {
      return Cases{{"S.New", run == 1 ? "FAILED" : "OK"}, {"S.Old", "OK"}};
    }
    return Cases{{"S.Old", "OK"}};
  };
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  EXPECT_THAT(said_, Contains("S.New did not run in //a:b_test with the "
                              "mistake that its Catches line names in a/b.cc"));
}

// A package may have many tests of one file that each leave out all but a case,
// such as those that inject faults: one that runs the case is to judge it.
TEST_F(FindUnprovenTest, EachCaseIsJudgedByATestThatRunsIt) {
  std::string programs;
  std::string cases = "TEST(S, Old) {}\nTEST(S, Moved) {}\n";
  // One more of them than are tried for a case that no mistake is seen by.
  constexpr int kCases = 5;
  for (int i = 0; i <= kCases; ++i) {
    absl::StrAppend(&programs, "//a:", i, "_test\n");
    Answer(absl::StrCat("kind('source file', deps(//a:", i, "_test, 2))"),
           {.output = "//a:b.cc\n"});
    if (i > 0) absl::StrAppend(&cases, "TEST(S, New", i, ") {}\n");
  }
  Write("a/b_test.cc", cases);
  Answer("let all = same_pkg_direct_rdeps(a/b_test.cc)", {.output = programs});
  Answer("tests(//...)", {.output = programs + "//a:b_test\n//a:c_test\n"});
  tools_.ends = [](std::string_view target, int run, std::string_view) {
    int number = target[std::string_view("//a:").size()] - '0';
    if (number < 1 || number > kCases) return Cases{{"S.Old", "OK"}};
    return Cases{{"S.Old", "OK"},
                 {absl::StrCat("S.New", number), run == 1 ? "FAILED" : "OK"}};
  };
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  // The one that runs none of them is not planted in vain.
  EXPECT_THAT(tools_.commands,
              Not(Contains(AllOf(HasSubstr("--runs_per_test="),
                                 HasSubstr("//a:0_test")))));
  // The test that each of them is compared with runs once without a mistake.
  EXPECT_THAT(tools_.commands,
              Contains(AllOf(HasSubstr(" //a:c_test"), HasSubstr(" test "),
                             Not(HasSubstr("--runs_per_test="))))
                  .Times(1));
  ExpectEachFailureIsTheResult();
  tools_.fails_at = 0;
  tools_.first_exit_code = kOtherError;
  EXPECT_THAT(Find(), StatusIs(absl::StatusCode::kInternal,
                               HasSubstr("cannot run the tests: ")));
  // Where they are compared with each other, all have run with the first.
  tools_.first_exit_code = 0;
  tools_.commands.clear();
  Answer("rdeps(//..., kind('cc_library', ", {.output = programs});
  EXPECT_THAT(Find(), IsOk());
  EXPECT_THAT(tools_.commands,
              Contains(AllOf(HasSubstr(" test "), HasSubstr("=errors "),
                             Not(HasSubstr("--runs_per_test="))))
                  .Times(1));
}

// One that fails the case as it is does not run it. Of the others, the second
// is there if no planted mistake says anything in the first, and one that left
// no log may still run it.
TEST_F(FindUnprovenTest, TheNextTestThatRunsTheCaseIsThereForIt) {
  std::string programs;
  constexpr int kLast = 3;
  for (int i = 0; i <= kLast; ++i) {
    absl::StrAppend(&programs, "//a:", i, "_test\n");
    Answer(absl::StrCat("kind('source file', deps(//a:", i, "_test, 2))"),
           {.output = "//a:b.cc\n"});
  }
  Answer("let all = same_pkg_direct_rdeps(a/b_test.cc)", {.output = programs});
  Answer("tests(//...)", {.output = programs + "//a:b_test\n//a:c_test\n"});
  // `code` is empty in the run that asks what each runs.
  tools_.ends = [](std::string_view target, int run, std::string_view code) {
    std::string_view end = run == 1 ? "FAILED" : "OK";
    if (target == "//a:0_test") return Cases{{"S.New", "FAILED"}};
    if (target == "//a:1_test" && !code.empty() && run == 0) {
      return Cases{{"S.New", "FAILED"}};
    }
    if (target == "//a:3_test" && code.empty()) return Cases{};
    if (!target.ends_with("_test") || target == "//a:c_test") {
      return Cases{{"S.Old", "OK"}};
    }
    return Cases{{"S.Old", "OK"}, {"S.New", std::string(end)}};
  };
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  EXPECT_THAT(tools_.commands, Contains(AllOf(HasSubstr("--runs_per_test="),
                                              HasSubstr("//a:2_test"))));
  EXPECT_THAT(tools_.commands,
              Not(Contains(AllOf(HasSubstr("--runs_per_test="),
                                 HasSubstr("//a:0_test")))));
}

// A name that is gone from where it was has moved. One that is still there has
// not, and the new case of that name may be a copy of it.
TEST_F(FindUnprovenTest, ACaseWhoseNameIsStillElsewhereIsNew) {
  Answer("git show f00d:a/gone_test.cc",
         {.output = "TEST(S, Moved) {}\nTEST(S, New) {}\n"});
  Write("a/gone_test.cc", "TEST(S, New) {}\n");
  ASSERT_OK_AND_ASSIGN(std::vector<Unproven> unproven, Find());
  ASSERT_THAT(unproven, SizeIs(1));
  EXPECT_EQ(unproven[0].test, "S.New");
}

// A MODULE.bazel that pins module m at `m`, beside one that it names by a tag,
// one without a remote, and one more that is pinned too.
std::string ModuleFile(std::string_view m) {
  return absl::StrCat(
      "module(name = \"p\")\n"
      "git_override(module_name = \"t\", tag = \"v1\", "
      "remote = \"https://host/t.git\")\n"
      "git_override(module_name = \"r\", commit = \"bcd\")\n"
      "git_override(module_name = \"m\", commit = \"",
      m,
      "\", remote = \"https://host/m.git\")\n"
      "git_override(module_name = \"n\", commit = \"cde\", "
      "remote = \"https://host/n.git\")\n");
}

// The base pins module m at abc, whose x/y_test.cc is `text`, and the head has
// the same pins.
class MovedCaseTest : public FindUnprovenTest {
 protected:
  void Pin(std::string_view text) {
    Answer("git show f00d:MODULE.bazel", {.output = ModuleFile("abc")});
    Answer("git show HEAD:MODULE.bazel", {.output = ModuleFile("abc")});
    Answer("git fetch", {});
    Answer("git ls-tree -r --name-only abc",
           {.output = "x/y.cc\nx/y_test.cc\n"});
    Answer("git ls-tree -r --name-only cde", {});
    Answer("git show abc:x/y_test.cc", {.output = std::string(text)});
  }

  absl::StatusOr<std::vector<std::string>> Judged() {
    ASSIGN_OR_RETURN(std::vector<Unproven> unproven, Find());
    std::vector<std::string> tests;
    tests.reserve(unproven.size());
    for (const Unproven &each : unproven) tests.push_back(each.test);
    return tests;
  }
};

// The line break of a formatter, in a literal too, changes no case.
TEST_F(MovedCaseTest, ACaseThatAPinnedModuleHasIsNotNew) {
  Write("a/b_test.cc",
        "TEST(S, Old) { Old(); }\nTEST(S, Moved) { Moved(); }\n"
        "TEST(S, New) { New(\"one two\"); }\n");
  Pin("// Moved from here.\n"
      "TEST(S, New) {\n  New(\"one \"\n      \"two\");\n}\n");
  EXPECT_THAT(Judged(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  EXPECT_THAT(said_,
              Contains("1 cases taken for moved from module m at abc"));
  EXPECT_THAT(tools_.commands,
              Contains(HasSubstr("git fetch -q --no-tags "
                                 "--no-write-fetch-head https://host/m.git "
                                 "abc")));
  // Nothing else is left to look for, and nothing to build.
  EXPECT_THAT(tools_.commands, Not(Contains(HasSubstr("host/n.git"))));
  EXPECT_THAT(tools_.commands,
              Not(Contains(testing::StartsWith("bazel "))));
}

TEST_F(MovedCaseTest, TheSameNameWithAnotherBodyOrSetUpIsJudged) {
  Pin("TEST(S, New) { Newer(); }\nTEST_F(S, New) { New(); }\n");
  EXPECT_THAT(Judged(), ::absl_testing::IsOkAndHolds(ElementsAre("S.New")));
}

// What the head pins is not what the project had.
TEST_F(MovedCaseTest, ACaseThatOnlyTheNewPinHasIsJudged) {
  Pin("TEST(S, Other) {}\n");
  Write("MODULE.bazel", ModuleFile("def"));
  Answer("git show HEAD:MODULE.bazel", {.output = ModuleFile("def")});
  Answer("git ls-tree -r --name-only def", {.output = "x/y_test.cc\n"});
  Answer("git show def:x/y_test.cc", {.output = "TEST(S, New) { New(); }\n"});
  EXPECT_THAT(Judged(), ::absl_testing::IsOkAndHolds(ElementsAre("S.New")));
}

TEST_F(MovedCaseTest, APinThatCannotBeReadIsAnError) {
  Pin("TEST(S, New) { New(); }\n");
  ExpectEachFailureIsTheResult();
  Answer("git fetch", {.exit_code = kGitFailed, .output = "no such host"});
  EXPECT_THAT(Find(), StatusIs(absl::StatusCode::kInternal,
                               HasSubstr("no such host")));
  Answer(":MODULE.bazel", {.output = "git_override(\n"});
  EXPECT_THAT(Find(), StatusIs(absl::StatusCode::kInvalidArgument));
}

TEST_F(FindUnprovenTest, EveryCaseOfAFileWithoutABaseIsNew) {
  Answer("git show f00d:a/b_test.cc", {.exit_code = kGitFailed});
  ASSERT_OK_AND_ASSIGN(std::vector<Unproven> unproven, Find());
  ASSERT_THAT(unproven, SizeIs(2));
  EXPECT_EQ(unproven[1].test, "S.Old");
}

TEST_F(FindUnprovenTest, WhatFailsIsTheResultAndLeavesNoMistake) {
  Name("S.New");
  ExpectEachFailureIsTheResult();
}

TEST_F(FindUnprovenTest, AFileThatKeepsItsMistakesIsAnError) {
  tools_.ends = [&](std::string_view, int run, std::string_view) {
    std::string code = absl::StrCat(tree_, "/a/b.cc");
    // The last of the runs, which has nothing to read any more.
    if (run == 0) {
      EXPECT_THAT(syscalls::unlink(code), IsOk());
      EXPECT_THAT(MakeDirectory(code), IsOk());
    }
    return Cases{{"S.New", "OK"}};
  };
  Answer("rdeps(//..., kind('cc_library'", {.output = "//a:b_test\n"});
  EXPECT_THAT(Find(), Not(IsOk()));
  EXPECT_THAT(said_, Contains("mistakes planted: 5"));
}

TEST_F(FindUnprovenTest, AFileOfNoUnitTestIsNotJudged) {
  Answer("let all = same_pkg_direct_rdeps(a/b_test.cc)",
         {.output = "//a:tool_bin\n"});
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  EXPECT_THAT(unjudged_, ElementsAre("not judged, as no unit test has it: "
                                     "a/b_test.cc"));
}

// Another module's, such as an example's: no query here finds it.
TEST_F(FindUnprovenTest, AFileThatBazelIgnoresIsNotJudged) {
  Write(".bazelignore", "# A module.\na/\n");
  Answer("let all = same_pkg_direct_rdeps(a/b_test.cc)",
         {.exit_code = kOtherError, .output = "ERROR: no such target"});
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  EXPECT_THAT(unjudged_, ElementsAre("not judged, as .bazelignore has its "
                                     "directory: a/b_test.cc"));
}

TEST_F(FindUnprovenTest, TheLineOfACaseThatBazelIgnoresIsNotTried) {
  Write(".bazelignore", "a\n");
  Name("S.New");
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  EXPECT_THAT(said_, Contains("not tried, as its case is not judged: the "
                              "Catches line of S.New in a/b.cc"));
}

// Nobody judged it where it was.
TEST_F(FindUnprovenTest, ACaseThatComesFromWhatBazelIgnoresIsNew) {
  Write(".bazelignore", "other\n");
  Answer("git diff --name-only",
         {.output = "a/b.cc\na/b_test.cc\na/gone_test.cc\nother/c_test.cc\n"});
  Answer("git show f00d:other/c_test.cc",
         {.output = "TEST(S, New) { New(); }\n"});
  ASSERT_OK_AND_ASSIGN(std::vector<Unproven> unproven, Find());
  ASSERT_THAT(unproven, SizeIs(1));
  EXPECT_EQ(unproven[0].test, "S.New");
}

TEST_F(FindUnprovenTest, AFileBesideWhatBazelIgnoresIsJudged) {
  Write(".bazelignore", "#\na/b\n");
  ASSERT_OK_AND_ASSIGN(std::vector<Unproven> unproven, Find());
  ASSERT_THAT(unproven, SizeIs(1));
  EXPECT_EQ(unproven[0].test, "S.New");
}

// So that the test may also be built for a proof, such as.
TEST_F(FindUnprovenTest, CasesThatALibraryHoldsAreJudgedByATestThatLinksIt) {
  Answer("let all = same_pkg_direct_rdeps(a/b_test.cc)",
         {.output = "//a:tool_bin\n"});
  Answer("kind('cc_library', same_pkg_direct_rdeps(a/b_test.cc))",
         {.output = "//a:b_test_lib\n"});
  Answer("let all = rdeps(//..., set(//a:b_test_lib), 1) in kind(cc_test, ",
         {.output = "//a:b_test\n"});
  // The code is a step further from the test than from the library.
  Answer("kind('source file', deps(set(//a:b_test_lib), 2))",
         {.output = "//a:b.cc\n//a:b_test.cc\n"});
  ASSERT_OK_AND_ASSIGN(std::vector<Unproven> unproven, Find());
  ASSERT_THAT(unproven, SizeIs(1));
  EXPECT_EQ(unproven[0].target, "//a:b_test");
  EXPECT_EQ(unproven[0].planted, 5);
  EXPECT_THAT(unjudged_, IsEmpty());
  ExpectEachFailureIsTheResult();
}

// One library may be linked into dozens of tests.
TEST_F(FindUnprovenTest, NoMoreThanAFewTestsAreTriedForACase) {
  std::string programs;
  for (std::string_view test : {"d", "e", "f", "g", "h"}) {
    absl::StrAppend(&programs, "//a:", test, "_test\n");
    Answer(absl::StrCat("kind('source file', deps(//a:", test, "_test, 2))"),
           {.output = "//a:b.cc\n"});
    ASSERT_THAT(
        MakeDirectory(absl::StrCat(tree_, "/logs/a/", test, "_test")), IsOk());
  }
  Answer("let all = same_pkg_direct_rdeps(a/b_test.cc)", {.output = programs});
  Answer("tests(//...)", {.output = programs});
  tools_.ends = [](std::string_view, int, std::string_view) {
    return Cases{{"S.Old", "OK"}};
  };
  ASSERT_OK_AND_ASSIGN(std::vector<Unproven> unproven, Find());
  ASSERT_THAT(unproven, SizeIs(1));
  EXPECT_EQ(unproven[0].target, "//a:g_test");
  EXPECT_THAT(tools_.built, SizeIs(4));
}

// a/guest_test.cc is in a guest, and //a:b_test uses the same code outside.
class FindUnprovenInGuestTest : public FindUnprovenTest {
 protected:
  void SetUp() override {
    FindUnprovenTest::SetUp();
    Write("a/guest_test.cc", "TEST(G, New) { New(); }\n");
    Answer("git diff --name-only",
           {.output = "a/b.cc\na/guest_test.cc\na/daemon.cc\n"});
    Answer("git show f00d:a/guest_test.cc", {.exit_code = kGitFailed});
    Answer("let all = same_pkg_direct_rdeps(a/guest_test.cc)",
           {.output = "//a:guest_test_bin\n"});
    Answer("deps(//a:guest_test_bin, 2)", {.output = "//a:b.cc\n"});
    Answer("rdeps(//...",
           {.output = "//a:b_test\n//a:c_test\n//a:guest_test_bin\n"});
    tools_.ends = [](std::string_view target, int run, std::string_view) {
      std::string end = run == 1 ? "FAILED" : "OK";
      if (target == "//a:guest_test") return Cases{{"G.New", end}};
      return Cases{{target == "//a:b_test" ? "S.Old" : "C.Other", end}};
    };
  }
};

TEST_F(FindUnprovenInGuestTest, ItIsComparedWithTheTestsOutside) {
  tools_.passes["//a:guest_test"] = "PASSED in 50.0s";
  ASSERT_OK_AND_ASSIGN(std::vector<Unproven> unproven, Find());
  ASSERT_THAT(unproven, SizeIs(1));
  EXPECT_EQ(unproven[0].target, "//a:guest_test");
  EXPECT_THAT(unproven[0].others, ElementsAre("C.Other", "S.Old"));
  // Only the guest is named as one. It takes longer to start, and the limit of
  // a test outside does not grow with it.
  for (std::string_view end :
       {"--test_timeout=320 --test_env=PLANTED_GUESTS=,//a:guest_test, -- "
        "//a:guest_test",
        "--test_timeout=121 --test_env=PLANTED_GUESTS=,//a:guest_test, "
        "--test_env=PLANTED_NUMBERS=,1, -- //a:b_test //a:c_test"}) {
    EXPECT_THAT(tools_.commands, Contains(testing::EndsWith(end)));
  }
  // A guest takes long to start, so there are fewer mistakes with one.
  constexpr int kLines = 250;
  Write("a/b.cc", Lines("f(1);\n", kLines));
  tools_.built.clear();
  EXPECT_THAT(Find(), IsOk());
  ASSERT_THAT(tools_.built, Not(IsEmpty()));
  EXPECT_THAT(tools_.built[0], PlantedMost(64));
}

// The kernel of a guest takes no long line.
TEST_F(FindUnprovenInGuestTest, FewCasesRunAgainAtOnceAfterACrash) {
  constexpr int kCases = 30;
  tools_.ends = [](std::string_view target, int mistake, std::string_view) {
    if (target != "//a:guest_test") return Cases{{"S.Old", "OK"}};
    Cases cases = {{"G.New", mistake == 1 ? "CRASH" : "OK"}};
    for (int i = 0; i < kCases; ++i) cases[absl::StrCat("H.Old", i)] = "OK";
    return cases;
  };
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  int again = 0;
  for (std::string_view command : tools_.commands) {
    constexpr std::string_view kFilter = " --test_filter=";
    size_t start = command.find(kFilter);
    if (start == std::string_view::npos) continue;
    ++again;
    size_t end = command.find(" -- ", start);
    EXPECT_LE(end - start - kFilter.size(), 600);
  }
  EXPECT_GT(again, 1);
}

TEST_F(FindUnprovenInGuestTest, WithoutAChangeOfItsCodeTheProgramsInItCount) {
  Write("a/daemon.cc", "f(1);\n");
  Answer("git diff --name-only",
         {.output = "a/guest_test.cc\na/daemon.cc\na/daemon_testonly.cc\n"});
  Answer("deps(//a:guest_test_bin, 2)", {.output = "//a:c.cc\n"});
  Answer("deps(//a:guest_test)",
         {.output = "//a:c.cc\n//a:daemon.cc\n//a:daemon_testonly.cc\n"
                    "//test/qemu:run.cc\n"});
  EXPECT_THAT(Find(), IsOk());
  EXPECT_THAT(said_, Contains(HasSubstr("other tests of //a:daemon.cc")));
  // What the guest has for tests is not what its test is for.
  EXPECT_THAT(said_, Not(Contains(HasSubstr("testonly"))));
  ExpectEachFailureIsTheResult();
  tools_.fails_at = 0;
  // It has none that changed.
  Write("a/c.cc", "f(1);\n");
  Answer("deps(//a:guest_test)", {.output = "//a:c.cc\n"});
  EXPECT_THAT(Find(), IsOk());
  EXPECT_THAT(said_, Contains(HasSubstr("other tests of //a:c.cc")));
}

TEST_F(FindUnprovenInGuestTest, AGuestThatItsOwnGuardStoppedIsNoVerdict) {
  constexpr std::string_view kStopped =
      "== RESULT: HANG-SUSPECTED (guest limit 840 s; see x) ==";
  auto output_of = [](std::string_view target, std::string_view line) {
    constexpr size_t kRule = 80;  // the line that Bazel ends it with
    return absl::StrCat("==================== Test output for ", target, ":\n",
                        line, "\n", std::string(kRule, '='), "\n");
  };
  tools_.passes["//a:guest_test"] = "FAILED in 840.0s";
  tools_.first_output = output_of("//a:guest_test", kStopped);
  EXPECT_THAT(Find(), StatusIs(absl::StatusCode::kFailedPrecondition,
                               HasSubstr("//a:guest_test (HANG-SUSPECTED)")));
  // One that only fails is said to fail, and so is a test outside a guest that
  // says the same.
  tools_.passes["//a:c_test"] = "FAILED in 0.1s";
  tools_.first_output =
      absl::StrCat(output_of("//a:guest_test", "== RESULT: FAIL (x) =="),
                   output_of("//a:c_test", kStopped));
  EXPECT_THAT(Find(), StatusIs(absl::StatusCode::kFailedPrecondition,
                               HasSubstr("fail as they are: //a:c_test, "
                                         "//a:guest_test")));
  // Nor has a run of the planted mistakes without one, if the guard stopped it.
  tools_.passes.clear();
  tools_.first_output = "";
  tools_.ends = [by_default = std::move(tools_.ends), kStopped](
                    std::string_view target, int run, std::string_view code) {
    Cases cases = by_default(target, run, code);
    if (run == 0) cases[std::string(kStopped)] = "";
    return cases;
  };
  EXPECT_THAT(Find(), StatusIs(absl::StatusCode::kFailedPrecondition,
                               HasSubstr("did not come to its end")));
}

TEST_F(FindUnprovenInGuestTest, IsComparedWithTheNearestFew) {
  std::string programs = "//a:b_test\n//z:gone_test_bin\n";
  std::string tests = "//a:guest_test\n//a:b_test\n";
  constexpr int kTests = 20;
  for (int test = 0; test < kTests; ++test) {
    absl::StrAppend(&programs, "//0:t", test, "_test\n//0:g", test,
                    "_test_bin\n");
    absl::StrAppend(&tests, "//0:t", test, "_test\n//0:g", test, "_test\n");
  }
  Answer("rdeps(//...", {.output = programs});
  Answer("tests(//...)", {.output = tests});
  ASSERT_THAT(MakeDirectory(absl::StrCat(tree_, "/logs/0")), IsOk());
  EXPECT_THAT(Find(), IsOk());
  EXPECT_THAT(said_, Contains("not compared, as they are too many: 27 other "
                              "tests of the same code"));
  EXPECT_THAT(said_, Contains(HasSubstr("beside 14 other tests")));
  EXPECT_THAT(tools_.commands,
              Contains(AllOf(HasSubstr("bazel test "), HasSubstr("//a:b_test"),
                             Not(HasSubstr("gone")))));
  // The guests among the others have a command of their own.
  EXPECT_THAT(tools_.commands,
              Not(Contains(AllOf(HasSubstr("--runs_per_test="),
                                 HasSubstr(" //0:t"), HasSubstr(" //0:g")))));
  EXPECT_THAT(tools_.commands, Contains(AllOf(HasSubstr("--runs_per_test="),
                                              HasSubstr(" //0:g"))));
}

TEST_F(FindUnprovenTest, LeavesOutWhatThisMachineDoesNotRun) {
  tools_.passes["//a:c_test"] = "SKIPPED";
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(SizeIs(1)));
  EXPECT_THAT(said_, Contains(HasSubstr("beside 0 other tests")));
  tools_.passes["//a:b_test"] = "SKIPPED";
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  EXPECT_THAT(unjudged_, ElementsAre("not judged, as it does not run on this "
                                     "machine: //a:b_test"));
}

// A flaky test, or one that fails only in one piece, or for want of something
// on this machine: nobody can say what the case catches, or what misses it.
TEST_F(FindUnprovenTest, ATestThatFailsAsItIsIsNoVerdict) {
  for (std::string_view test : {"//a:b_test", "//a:c_test"}) {
    tools_.passes = {{std::string(test), "FAILED in 0.1s"}};
    EXPECT_THAT(Find(), StatusIs(absl::StatusCode::kFailedPrecondition,
                                 HasSubstr(absl::StrCat(
                                     "fail as they are: ", test, ";"))));
  }
  // A manual one is not run with the others, and may well fail so.
  Answer("attr(tags, '\\bmanual\\b', set(//a:b_test))",
         {.output = "//a:b_test\n"});
  tools_.passes = {{"//a:b_test", "FAILED in 0.1s"}};
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  EXPECT_THAT(unjudged_, ElementsAre("not judged, as it is manual and fails "
                                     "here: //a:b_test"));
  ExpectEachFailureIsTheResult();
}

// Such as a kernel for a guest, which a program with that code builds.
TEST_F(FindUnprovenTest, LeavesOutWhatIsBuiltByProgramsWithTheMistakes) {
  std::string_view asked = " rdeps(deps(set(//a:c_test)), set(//a:b.cc))";
  Answer(asked, {.output = "//a:b.cc\n//a:c_test\n//a:image\n"});
  Answer(absl::StrCat(" --notool_deps", asked),
         {.output = "//a:b.cc\n//a:c_test\n"});
  Answer(
      " set(//a:c_test) intersect rdeps(deps(set(//a:c_test)), "
      "set(//a:image))",
      {.output = "//a:c_test\n"});
  EXPECT_THAT(Find(), IsOk());
  EXPECT_THAT(said_, Contains("not compared, as programs with this code build "
                              "what they use: 1 other tests"));
  EXPECT_THAT(said_, Contains(HasSubstr("beside 0 other tests")));
  ExpectEachFailureIsTheResult();
}

TEST_F(FindUnprovenTest, AFirstRunThatSaysNothingIsAnError) {
  for (int exit_code : {1, 3, 4}) {
    tools_.first_exit_code = exit_code;
    EXPECT_THAT(Find(), IsOk());
  }
  tools_.first_exit_code = kOtherError;
  EXPECT_THAT(Find(), StatusIs(absl::StatusCode::kInternal,
                               HasSubstr("cannot run the tests: ")));
  tools_.first_exit_code = 0;
  tools_.left_out = "//a:c_test";
  EXPECT_THAT(Find(), StatusIs(absl::StatusCode::kInternal,
                               HasSubstr("says nothing of //a:c_test: ")));
  EXPECT_THAT(tools_.commands.back(),
              // A project's own setting may leave out what passes.
              HasSubstr(" --test_summary=short "));
}

// What a machine takes for a test decides nothing of what is compared.
TEST_F(FindUnprovenTest, NoTestIsLeftOutForItsTime) {
  tools_.passes["//a:b_test"] = "PASSED in 300.0s";
  tools_.passes["//a:c_test"] = "(cached) PASSED in 500.0s";
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(SizeIs(1)));
  EXPECT_THAT(said_, Contains(HasSubstr("beside 1 other tests")));
}

// It would take minutes for each mistake. What it declares says so.
TEST_F(FindUnprovenTest, ATestWithShardsThatIsNotSmallIsNotCompared) {
  Answer("$all) - attr(size, '^small$', $all)", {.output = "//a:c_test\n"});
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(SizeIs(1)));
  EXPECT_THAT(tools_.commands,
              Contains(HasSubstr("let all = set(//a:c_test) in "
                                 "attr(shard_count, "
                                 "'^([2-9]|[1-9][0-9]+)$', $all) - ")));
  EXPECT_THAT(said_, Contains("not compared, as they are slow in one piece: "
                              "//a:c_test"));
  EXPECT_THAT(said_, Contains(HasSubstr("beside 0 other tests")));

  // One in a guest may be small and take minutes too.
  Answer("rdeps(//..., kind('cc_library', ",
         {.output = "//a:b_test\n//a:guest_test_bin\n"});
  Answer("$all) - (attr(size, '^small$', $all) - set(//a:guest_test))",
         {.output = "//a:guest_test\n"});
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(SizeIs(1)));
  EXPECT_THAT(said_, Contains("not compared, as they are slow in one piece: "
                              "//a:guest_test"));
}

// A time or a machine stands in the way, so that another run may say.
TEST_F(FindUnprovenTest, ATestThatGaveNoResultIsNoVerdict) {
  for (std::string_view status :
       {"TIMEOUT in 900.0s", "NO STATUS", "FAILED TO BUILD",
        "FLAKY, failed in 1 out of 2 in 0.1s"}) {
    for (std::string_view test : {"//a:b_test", "//a:c_test"}) {
      tools_.passes = {{std::string(test), std::string(status)}};
      EXPECT_THAT(
          Find(),
          StatusIs(absl::StatusCode::kFailedPrecondition,
                   HasSubstr(absl::StrCat("gave no result: ", test, " ("))))
          << status;
    }
  }
  // The guard only ends a hang, also of what has shards, which run here in one
  // piece.
  EXPECT_THAT(tools_.commands,
              Contains(AllOf(HasSubstr(" --test_sharding_strategy=disabled "),
                             HasSubstr(" --test_timeout=3600 "),
                             HasSubstr(" --nocache_test_results "),
                             HasSubstr(" --test_output=errors "))));
}

// Both cases of a/b_test.cc catch the first mistake, and the run of `test`
// without one has `cases`.
auto EndsWithoutAMistake(std::string_view test, const Cases &cases) {
  return [=](std::string_view target, int run, std::string_view) {
    if (target == test && run == 0) return cases;
    if (target == "//a:c_test") return Cases{{"C.Other", "OK"}};
    std::string end = run == 1 ? "FAILED" : "OK";
    return Cases{{"S.New", end}, {"S.Old", end}};
  };
}

// Such as by the limit of the time that a program may work.
TEST_F(FindUnprovenTest, ARunWithoutAMistakeThatWasStoppedIsNoVerdict) {
  for (const Cases &stopped :
       {Cases{{"S.New", "RUN"}}, Cases{{"-- Test timed out at noon --", ""}}}) {
    for (std::string_view test : {"//a:b_test", "//a:c_test"}) {
      tools_.ends = EndsWithoutAMistake(test, stopped);
      EXPECT_THAT(
          Find(),
          StatusIs(absl::StatusCode::kFailedPrecondition,
                   HasSubstr(absl::StrCat("the run without a mistake of ", test,
                                          " did not come to its end"))));
    }
  }
}

// A guard that fires says that the run may hang, not what the mistake does.
TEST_F(FindUnprovenTest, ARunThatAHangGuardStoppedIsNoCatch) {
  Write("a/b_test.cc", "TEST(S, Old) { Old(); }\nTEST(S, Stuck) { Stuck(); }\n");
  // With the first mistake, S.Stuck has no end, and the log has `more`.
  auto stuck = [](const Cases &more, std::string_view also_fails_with) {
    return [=](std::string_view target, int run, std::string_view) {
      if (target == "//a:c_test") return Cases{{"C.Other", "OK"}};
      Cases cases = {{"S.Old", "OK"}, {"S.Stuck", "OK"}};
      if (absl::StrCat(run) == also_fails_with) cases["S.Stuck"] = "FAILED";
      if (run != 1) return cases;
      cases["S.Stuck"] = "RUN";
      cases.insert(more.begin(), more.end());
      return cases;
    };
  };
  // Such as by the limit of the time that a program may work: a catch.
  tools_.ends = stuck({}, "");
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));

  Cases timed_out = {{"-- Test timed out at noon --", ""}};
  tools_.ends = stuck(timed_out, "");
  EXPECT_THAT(
      Find(),
      StatusIs(
          absl::StatusCode::kFailedPrecondition,
          AllOf(HasSubstr("a hang guard stopped runs with planted mistakes ("
                          "S.Stuck of //a:b_test with a/b.cc:"),
                HasSubstr("), and without them these may repeat a check: "
                          "S.Stuck"))));
  EXPECT_THAT(ReadFileToString(absl::StrCat(tree_, "/a/b.cc")),
              ::absl_testing::IsOkAndHolds(kCode));

  // Another mistake still shows it.
  tools_.ends = stuck(timed_out, "2");
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
}

// The Catches line of S.Stuck names a mistake that hangs it. S.Old misses none
// of the planted ones that S.Stuck catches.
class FindHangTest : public FindUnprovenTest {
 protected:
  // How cases end in the first and in the second of two runs.
  struct Ends {
    Cases first;
    Cases second;
  };

  void SetUp() override {
    FindUnprovenTest::SetUp();
    Write("a/b_test.cc",
          "TEST(S, Old) { Old(); }\nTEST(S, Stuck) { Stuck(); }\n");
    NameTheHang("; hangs");
    tools_.ends = [this](std::string_view target, int run,
                         std::string_view code) {
      return target == "//a:b_test" ? EndsOfOwn(run, code)
                                    : EndsOfOther(run, code);
    };
  }

  static bool HasTheNamed(std::string_view code) {
    return absl::StrContains(code, "F(bool)");
  }

  Cases EndsOfOther(int run, std::string_view code) const {
    if (!HasTheNamed(code)) return others_without_it_;
    return run == 1 ? others_with_it_.first : others_with_it_.second;
  }

  Cases EndsOfOwn(int run, std::string_view code) const {
    if (HasTheNamed(code)) {
      return run == 1 ? with_it_.first : with_it_.second;
    }
    if (!absl::StrContains(code, "IsPlanted_")) {
      return run == 1 ? without_it_.first : without_it_.second;
    }
    if (run == 1) return {{"S.Old", "FAILED"}, {"S.Stuck", "FAILED"}};
    return planted_;
  }

  void NameTheHang(std::string_view how) {
    Answer("git log",
           {.output = absl::StrCat("a: b\n\nCatches: S.Stuck in a/b.cc: "
                                   "`F(bool a)` becomes `F(bool)`",
                                   how, "; kind: none: x\n")});
  }

  const Cases passes_ = {{"S.Old", "OK"}, {"S.Stuck", "OK"}};
  const Cases hangs_ = {{"-- Test timed out at noon --", ""},
                        {"S.Old", "OK"},
                        {"S.Stuck", "RUN"}};
  // With the mistake that is named, and with none.
  Ends with_it_ = {.first = hangs_, .second = hangs_};
  Ends others_with_it_ = {.first = {{"C.Other", "OK"}},
                          .second = {{"C.Other", "OK"}}};
  Ends without_it_ = {.first = passes_, .second = passes_};
  Cases others_without_it_ = {{"C.Other", "OK"}};
  // With the switches, and none of them on.
  Cases planted_ = passes_;
};

TEST_F(FindHangTest, AHangThatTheLineNamesIsACatch) {
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  EXPECT_THAT(said_, Contains("caught by a hang: the mistake that the Catches "
                              "line of S.Stuck names in a/b.cc"));
  // An instance of a case or of its suite is the case too.
  constexpr std::string_view kEnd =
      "S.Stuck:S.Stuck/*:*/S.Stuck:*/S.Stuck/*:S/*.Stuck:*/S/*.Stuck "
      "-- //a:b_test";
  // Alone, without the mistake and with it, and then all but it.
  EXPECT_THAT(tools_.commands,
              Contains(testing::EndsWith(absl::StrCat(" --test_filter=", kEnd)))
                  .Times(2));
  EXPECT_THAT(tools_.commands, Contains(testing::EndsWith(absl::StrCat(
                                   " --test_filter=-", kEnd, " //a:c_test"))));
  EXPECT_THAT(said_, Not(Contains(HasSubstr("is left out of"))));
  EXPECT_THAT(ReadFileToString(absl::StrCat(tree_, "/a/b.cc")),
              ::absl_testing::IsOkAndHolds(kCode));
  ExpectEachFailureIsTheResult();
}

// Such as the same program on another kernel. It is no other check there, also
// if no planted mistake let S.Stuck run.
TEST_F(FindHangTest, TheCaseIsLeftOutOfEachTestThatHasIt) {
  Cases hangs = {{"-- Test timed out at noon --", ""},
                 {"C.Other", "OK"},
                 {"S.Stuck", "RUN"}};
  others_without_it_ = {{"C.Other", "OK"}, {"S.Stuck", "OK"}};
  others_with_it_ = {.first = hangs, .second = hangs};
  planted_ = {{"S.Old", "OK"}};
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  constexpr std::string_view kLeftOut =
      "with that mistake, S.Stuck is left out of these too, which have it or "
      "left no log: //a:c_test";
  EXPECT_THAT(said_, Contains(kLeftOut));
  // BuildBuddy sends no log that says whether it has the case.
  others_without_it_ = {{"C.Other", "OK"}};
  for (int lost : {1, 2}) {
    tools_.crashes = [this, lost](std::string_view target, int run, int) {
      return target == "//a:c_test" && run == lost &&
             absl::StrContains(tools_.commands.back(), " --test_filter=S.");
    };
    said_.clear();
    EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
    EXPECT_THAT(said_, Contains(kLeftOut));
  }
}

// Such as one kernel alone that can do what the case is about. That test has to
// show by itself that it is the mistake that hangs the case.
TEST_F(FindHangTest, AHangInAnotherTestThatHasTheCaseIsACatch) {
  Cases passes = {{"C.Other", "OK"}, {"S.Stuck", "OK"}};
  Cases hangs = {{"-- Test timed out at noon --", ""},
                 {"C.Other", "OK"},
                 {"S.Stuck", "RUN"}};
  with_it_ = {.first = passes_, .second = passes_};
  others_without_it_ = passes;
  others_with_it_ = {.first = hangs, .second = hangs};
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  EXPECT_THAT(said_, Contains("caught by a hang: the mistake that the Catches "
                              "line of S.Stuck names in a/b.cc, in "
                              "//a:c_test"));
  ExpectEachFailureIsTheResult();
  tools_.fails_at = 0;
  // Not in both runs.
  others_with_it_ = {.first = hangs, .second = passes};
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(SizeIs(1)));
  // Nor if it does not pass there as it is.
  others_with_it_ = {.first = hangs, .second = hangs};
  others_without_it_ = {{"C.Other", "OK"}, {"S.Stuck", "FAILED"}};
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(SizeIs(1)));
}

// It may be the machine that stopped one.
TEST_F(FindHangTest, AHangInOneRunOfTheTwoIsNoCatch) {
  for (const Ends &ends : {Ends{.first = hangs_, .second = passes_},
                           Ends{.first = passes_, .second = hangs_}}) {
    with_it_ = ends;
    said_.clear();
    ASSERT_OK_AND_ASSIGN(std::vector<Unproven> unproven, Find());
    ASSERT_THAT(unproven, SizeIs(1));
    EXPECT_THAT(unproven[0].untrue, HasSubstr("does not hang"));
    EXPECT_THAT(said_,
                Contains("S.Stuck does not hang, alone and in both runs, "
                         "with the mistake that its Catches line names "
                         "in a/b.cc"));
  }
}

// Such as one of what ends the program, after all cases.
TEST_F(FindHangTest, AHangOutsideTheCaseIsNoCatch) {
  Cases after_it = {
      {"-- Test timed out at noon --", ""}, {"S.Old", "OK"}, {"S.Stuck", "OK"}};
  with_it_ = {.first = after_it, .second = after_it};
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(SizeIs(1)));
  EXPECT_THAT(said_, Contains(HasSubstr("S.Stuck does not hang, alone")));
}

// The mistake is then not what hangs it.
TEST_F(FindHangTest, WithoutAPassAloneWithoutTheMistakeThereIsNoCatch) {
  Cases fails = {{"S.Old", "OK"}, {"S.Stuck", "FAILED"}};
  Cases is_not_there = {{"S.Old", "OK"}, {"S.Gone", "OK"}};
  for (const Cases &cases : {hangs_, fails, is_not_there}) {
    for (const Ends &ends : {Ends{.first = cases, .second = passes_},
                             Ends{.first = passes_, .second = cases}}) {
      without_it_ = ends;
      said_.clear();
      EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(SizeIs(1)));
      EXPECT_THAT(said_,
                  Contains("a hang of S.Stuck would be no catch, as it does "
                           "not pass alone, in both runs, without a mistake"));
    }
  }
  // Nor does a run that BuildBuddy sent no log of say that it passes.
  without_it_ = {.first = passes_, .second = passes_};
  tools_.crashes = [this](std::string_view, int, int) {
    return absl::StrContains(tools_.commands.back(), " --test_filter=S.");
  };
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(SizeIs(1)));
}

// Nothing is known of the line then: another test may run the case.
TEST_F(FindHangTest, AHangThatIsNotShownSaysNothingOfACaseThatIsNotSeen) {
  planted_ = {{"S.Old", "OK"}};
  with_it_ = {.first = passes_, .second = passes_};
  // It does not pass alone without the mistake, or does not hang with it.
  for (const Ends &without : {Ends{.first = hangs_, .second = hangs_},
                              Ends{.first = passes_, .second = passes_}}) {
    without_it_ = without;
    ASSERT_OK_AND_ASSIGN(std::vector<Unproven> unproven, Find());
    ASSERT_THAT(unproven, SizeIs(1));
    EXPECT_TRUE(unproven[0].unseen);
    EXPECT_EQ(unproven[0].untrue, "");
  }
}

// It may catch the mistake too, also if no planted mistake let S.Stuck run, so
// that none says which checks it may repeat.
TEST_F(FindHangTest, AHangOfAnotherTestIsNoVerdict) {
  Cases old_hangs = {{"-- Test timed out at noon --", ""},
                     {"S.Old", "RUN"},
                     {"S.Stuck", "RUN"}};
  Cases other_hangs = {{"-- Test timed out at noon --", ""},
                       {"C.Other", "RUN"}};
  for (const Cases &planted : {passes_, Cases{{"S.Old", "OK"}}}) {
    planted_ = planted;
    with_it_ = {.first = old_hangs, .second = old_hangs};
    others_with_it_ = {.first = {{"C.Other", "OK"}},
                       .second = {{"C.Other", "OK"}}};
    EXPECT_THAT(Find(), StatusIs(absl::StatusCode::kFailedPrecondition,
                                 HasSubstr("could not say, as a hang guard")));
  }
  with_it_ = {.first = hangs_, .second = hangs_};
  others_with_it_ = {.first = other_hangs, .second = other_hangs};
  EXPECT_THAT(Find(), StatusIs(absl::StatusCode::kFailedPrecondition,
                               HasSubstr("could not say, as a hang guard")));
}

TEST_F(FindHangTest, AHangThatTheLineDoesNotNameIsNoCatch) {
  NameTheHang("");
  EXPECT_THAT(Find(), StatusIs(absl::StatusCode::kFailedPrecondition,
                               HasSubstr("could not say, as a hang guard")));
  EXPECT_THAT(tools_.commands, Not(Contains(HasSubstr(" --test_filter="))));
  // Another test hangs with it, and what S.Old does may be all that it does.
  Cases both_fail = {{"S.Old", "FAILED"}, {"S.Stuck", "FAILED"}};
  Cases other_hangs = {{"-- Test timed out at noon --", ""},
                       {"C.Other", "RUN"}};
  with_it_ = {.first = both_fail, .second = both_fail};
  others_with_it_ = {.first = other_hangs, .second = other_hangs};
  EXPECT_THAT(Find(), StatusIs(absl::StatusCode::kFailedPrecondition,
                               HasSubstr("(C.Other of //a:c_test with the "
                                         "mistake that the Catches line of "
                                         "S.Stuck names in a/b.cc), and")));
}

TEST_F(FindUnprovenTest, WhatTheTestsDeclareSaysHowManyMistakesThereAre) {
  constexpr int kLines = 250;
  std::string code = Lines("f(1);\n", kLines);
  Write("a/b.cc", code);
  // Small and without shards, however long they take.
  tools_.passes["//a:c_test"] = "PASSED in 25.0s";
  EXPECT_THAT(Find(), IsOk());
  ASSERT_THAT(tools_.built, Not(IsEmpty()));
  EXPECT_THAT(tools_.built[0], PlantedMost(400));
  EXPECT_THAT(
      tools_.commands,
      Contains(HasSubstr(
          "let all = set(//a:b_test //a:c_test) in attr(shard_count, "
          "'^([2-9]|[1-9][0-9]+)$', $all) + ($all - attr(size, '^small$', "
          "$all))")));
  // One of them has shards, or is not small.
  Answer("attr(size, ", {.output = "//a:c_test\n"});
  tools_.built.clear();
  EXPECT_THAT(Find(), IsOk());
  ASSERT_THAT(tools_.built, Not(IsEmpty()));
  EXPECT_THAT(tools_.built[0], PlantedMost(64));
}

// The limits only end a hang, so a busy machine must not come near them: four
// times what the slowest test took, and minutes besides.
TEST_F(FindUnprovenTest, TheLimitsOfAPlantedRunOnlyEndAHang) {
  EXPECT_THAT(Find(), IsOk());
  EXPECT_THAT(tools_.commands,
              Contains(AllOf(HasSubstr(" --runs_per_test=6 "),
                             HasSubstr(" --test_timeout=121 "))));
  tools_.passes["//a:c_test"] = "PASSED in 19.5s";
  tools_.commands.clear();
  EXPECT_THAT(Find(), IsOk());
  EXPECT_THAT(tools_.built,
              ElementsAre(HasSubstr("rlimit work = {61, 66};"),
                          HasSubstr("rlimit work = {255, 260};")));
  EXPECT_THAT(tools_.commands,
              Contains(AllOf(HasSubstr(" --runs_per_test="),
                             HasSubstr(" --test_timeout=198 "),
                             testing::EndsWith(" -- //a:c_test"))));
}

TEST_F(FindUnprovenTest, CasesInPlaceOfOthersAreNotNew) {
  Answer("git show f00d:a/b_test.cc", {.output = "TEST(S, Old) {}\n"
                                                 "TEST(S, OldName) {}\n"});
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  EXPECT_THAT(
      said_, ElementsAre("not judged, as 1 other cases are gone: a/b_test.cc"));
}

TEST_F(FindUnprovenTest, TriesTheMistakesOfTheAddedLinesFirst) {
  constexpr int kLines = 1000;
  std::string code = Lines("f(1);\n", kLines);
  Write("a/b.cc", code);
  // Lines 500 to 502, each with one mistake.
  Answer("git diff --unified=0",
         {.output = "+++ b/a/b.cc\n@@ -499,0 +500,3 @@\n+a\n+b\n+c\n"});
  EXPECT_THAT(Find(), IsOk());
  ASSERT_THAT(tools_.built, Not(IsEmpty()));
  std::vector<std::string> lines = absl::StrSplit(
      tools_.built[0].substr(tools_.built[0].find("#line 1\n")), '\n');
  for (size_t line : {500U, 501U, 502U}) {
    EXPECT_THAT(lines[line], HasSubstr("IsPlanted_("));
  }
  // And others, but not all.
  EXPECT_THAT(lines, Contains("f(1);").Times(testing::Gt(500)));

  // Not those that only other commits add, such as another pull request's in a
  // batch of the queue.
  Commits({"a/b_test.cc\n", "a/b.cc\n"});
  Answer("kind('source file', deps(//a:b_test, 2))",
         {.output = "//a:b.cc\n//a:b_test.cc\n"});
  tools_.built.clear();
  EXPECT_THAT(Find(), IsOk());
  ASSERT_THAT(tools_.built, Not(IsEmpty()));
  lines = absl::StrSplit(
      tools_.built[0].substr(tools_.built[0].find("#line 1\n")), '\n');
  EXPECT_THAT(std::vector({lines[500], lines[501], lines[502]}),
              Contains("f(1);"));
}

// What `git blame --porcelain` says of the lines `first` to `last` of a file
// that the commit of forty `id`s has added.
std::string Blame(char id, int first, int last) {
  constexpr size_t kIdLength = 40;
  std::string out;
  for (int line = first; line <= last; ++line) {
    absl::StrAppend(&out, std::string(kIdLength, id), " ", line, " ", line,
                    "\n\tx\n");
  }
  return out;
}

// Two commits each add a case. The first adds more mistakes than can be
// planted, and the second's are in the file that comes last. A third adds no
// case.
TEST_F(FindUnprovenTest, EachCommitWithACaseGetsItsTurnWhereNotAllCanBePlanted) {
  // Of a/b.cc, the range adds the first kAdded lines, of which the commit with
  // S.New wrote kOfNew. It adds all of a/c.cc, which S.Newer's commit wrote.
  constexpr int kLines = 1000;
  constexpr int kAdded = 900;
  constexpr int kOfNew = 850;
  constexpr int kOfNewer = 10;
  Write("a/b.cc", Lines("f(1);\n", kLines));
  Write("a/c.cc", Lines("g(1);\n", kOfNewer));
  Write("a/b_test.cc",
        "TEST(S, Old) { Old(); }\nTEST(S, Moved) { Moved(); }\n"
        "TEST(S, New) { New(); }\nTEST(S, Newer) { Newer(); }\n");
  Answer("git diff --name-only",
         {.output = "a/b.cc\na/b_test.cc\na/c.cc\na/gone_test.cc\n"});
  Answer("git diff --unified=0",
         {.output = absl::StrCat("+++ b/a/b.cc\n@@ -0,0 +1,", kAdded, " @@\n",
                                 Lines("+x\n", kAdded),
                                 "+++ b/a/c.cc\n@@ -0,0 +1,", kOfNewer,
                                 " @@\n", Lines("+x\n", kOfNewer))});
  Answer("same_pkg_direct_rdeps(set(//a:b.cc //a:c.cc)))",
         {.output = "//a:b_test\n//a:c_test\n"});
  Answer("set(//a:b.cc //a:c.cc), ", {});
  // The lines of the two cases.
  constexpr int kNewAt = 3;
  constexpr int kNewerAt = 4;
  Answer("git blame --porcelain f00d..HEAD -- a/b_test.cc",
         {.output = absl::StrCat(Blame('2', kNewAt, kNewAt),
                                 Blame('3', kNewerAt, kNewerAt))});
  Answer("git blame --porcelain f00d..HEAD -- a/b.cc",
         {.output = absl::StrCat(Blame('2', 1, kOfNew),
                                 Blame('1', kOfNew + 1, kAdded))});
  Answer("git blame --porcelain f00d..HEAD -- a/c.cc",
         {.output = Blame('3', 1, kOfNewer)});
  // In the first build already.
  tools_.build = [this](size_t build, std::string_view) {
    if (build == 1) {
      EXPECT_THAT(
          ReadFileToString(absl::StrCat(tree_, "/a/c.cc")),
          ::absl_testing::IsOkAndHolds(HasSubstr("if (!IsPlanted_(")));
    }
    return groundrules::CommandResult{};
  };
  EXPECT_THAT(Find(), IsOk());
  EXPECT_THAT(
      said_,
      testing::IsSupersetOf(
          {"commit 33333333: 19 of the 19 mistakes on its lines are to be "
           "planted",
           "commit 22222222: 1581 of the 1699 mistakes on its lines are to be "
           "planted",
           "commit 11111111: 0 of the 100 mistakes on its lines are to be "
           "planted"}));
  // Without knowing whose the lines are, there is no verdict.
  Answer("git blame --porcelain f00d..HEAD -- a/c.cc", {.exit_code = 1});
  EXPECT_THAT(Find(), Not(IsOk()));
  Answer("git blame --porcelain f00d..HEAD -- a/b_test.cc", {.exit_code = 1});
  EXPECT_THAT(Find(), Not(IsOk()));
}

// In a batch of the queue, the range has the commits of other pull requests.
TEST_F(FindUnprovenTest, WhatOnlyOtherCommitsChangeIsNotTheTests) {
  Answer("git diff --name-only", {.output = "a/b_test.cc\na/tool.cc\n"});
  Write("a/tool.cc", "f(1);\n");
  // It has a/tool.cc only further off, such as in a program that it reads.
  Answer("kind('source file', deps(//a:b_test, 2))",
         {.output = "//a:b_test.cc\n"});
  Answer("deps(//a:b_test)) ", {.output = "//a:tool.cc\n"});
  Answer("same_pkg_direct_rdeps(set(//a:tool.cc))", {.output = "//a:tool\n"});
  Answer(" --notool_deps let proofs = ", {});
  Commits({"a/b_test.cc\n", "a/tool.cc\n"});
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  EXPECT_THAT(said_, ElementsAre("not judged, as it uses no code directly: "
                                 "//a:b_test"));
  // A commit that changes the test file changes it too.
  said_.clear();
  Commits({"a/tool.cc\n", "a/b_test.cc\na/tool.cc\n"});
  EXPECT_THAT(Find(), IsOk());
  EXPECT_THAT(said_, Contains(HasSubstr("other tests of //a:tool.cc")));
}

TEST_F(FindUnprovenTest, ARangeWithoutANewCaseNeedsNoBuild) {
  Answer("git show", {.output = "TEST(S, New) {}\nTEST(S, Old) {}\n"
                                "TEST(S, Moved) {}\n"});
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  EXPECT_THAT(tools_.commands, Not(Contains(HasSubstr("bazel"))));
}

TEST_F(FindUnprovenTest, ATestOfNoCodeIsNotJudged) {
  Answer("kind('source file'", {.output = "//a:b_test.cc\n//a:x.txt\n"
                                          "//a/testonly:c.h\n"});
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  EXPECT_THAT(said_, ElementsAre("not judged, as it uses no code directly: "
                                 "//a:b_test"));
}

TEST_F(FindUnprovenTest, WithoutAChangeOfCodeItTakesTheFilesOfTheName) {
  Answer("git diff", {.output = "a/b_test.cc\n"});
  Answer("set(//a:b.cc //a:b.h)", {.output = "//a:b_test\n"});
  EXPECT_THAT(Find(), IsOk());
  // And all, if there is none.
  Write("a/c.cc", "");
  Write("a/d.cc", "");
  Answer("kind('source file'", {.output = "//a:c.cc\n//a:d.cc\n"});
  Answer("set(//a:c.cc //a:d.cc)", {.output = "//a:b_test\n"});
  EXPECT_THAT(Find(), IsOk());
}

// a/testonly/b.cc is what a/b_test.cc is named for, and a/testonly/c.cc a
// helper that it uses.
class FindUnprovenTestonlyTest : public FindUnprovenTest {
 protected:
  void SetUp() override {
    FindUnprovenTest::SetUp();
    ASSERT_THAT(MakeDirectory(absl::StrCat(tree_, "/a/testonly")), IsOk());
    Write("a/testonly/b.cc", kCode);
    Write("a/testonly/c.cc", kCode);
    Answer("kind('source file', deps(//a:b_test, 2))",
           {.output = "//a:b.cc\n//a/testonly:b.cc\n//a/testonly:c.cc\n"});
    // Who else uses the files, and no proofs of them.
    Answer("rdeps(//..., kind('cc_library', same_pkg_direct_rdeps(set(",
           {.output = "//a:b_test\n//a:c_test\n"});
    Answer(" --notool_deps let proofs = kind(planted_proof_test, rdeps(//..., ",
           {});
  }

  void Change(std::string files) {
    Answer("git diff --name-only", {.output = std::move(files)});
  }

  // The files in which the mistakes are.
  std::string Planted() {
    said_.clear();
    EXPECT_THAT(Find(), IsOk());
    for (const std::string &line : said_) {
      constexpr std::string_view kBefore = " other tests of ";
      size_t at = line.find(kBefore);
      if (at != std::string::npos) return line.substr(at + kBefore.size());
    }
    return "none";
  }
};

// The code for tests of its name is the test's always. A mistake in a helper
// that only one case calls would make any case seem to be alone, so another
// counts only if the change is to nothing else.
TEST_F(FindUnprovenTestonlyTest, CodeForTestsIsPlantedIfTheTestIsForIt) {
  Change("a/b_test.cc\n");
  EXPECT_EQ(Planted(), "//a/testonly:b.cc //a:b.cc");
  Change("a/testonly/c.cc\na/b_test.cc\n");
  EXPECT_EQ(Planted(), "//a/testonly:b.cc //a/testonly:c.cc //a:b.cc");
  Change("a/b.cc\na/testonly/c.cc\na/b_test.cc\n");
  EXPECT_EQ(Planted(), "//a/testonly:b.cc //a:b.cc");
}

TEST_F(FindUnprovenTestonlyTest, AMistakeMayBeNamedInTestonlyCodeThatIsTested) {
  Change("a/b_test.cc\n");
  Name("S.New", "a/testonly/b.cc");
  EXPECT_THAT(Find(), IsOk());
  Name("S.New", "a/testonly/c.cc");
  EXPECT_THAT(Find(), StatusIs(absl::StatusCode::kInvalidArgument,
                               HasSubstr("which //a:b_test does not test")));
}

// A helper's own code shows what its caller does. What a .bzl beside it puts in
// the arguments of the test is what the test tests.
TEST_F(FindUnprovenTestonlyTest, AMistakeMayBeNamedInARuleThatSetsArguments) {
  std::string rule = absl::StrCat(tree_, "/a/testonly/d.bzl");
  Write("a/testonly/d.bzl", "def F(bool a)\n");
  Change("a/b_test.cc\na/gone_test.cc\n");
  Name("S.New", "a/testonly/d.bzl");
  auto has_it = [&] {
    absl::StatusOr<std::string> text = ReadFileToString(rule);
    return text.ok() && absl::StrContains(*text, "F(bool)");
  };
  tools_.ends = [&](std::string_view target, int, std::string_view) {
    if (target == "//a:c_test") return Cases{{"C.Other", "OK"}};
    return Cases{{"S.New", has_it() ? "FAILED" : "OK"}, {"S.Old", "OK"}};
  };
  // Something else of the rule changes with it, and no argument.
  tools_.printed = [&] {
    return absl::StrCat("cc_test(\n  deps = [", has_it() ? "1" : "",
                        "],\n  args = [\"-a\"],\n)\n");
  };
  EXPECT_THAT(Find(), StatusIs(absl::StatusCode::kInvalidArgument,
                               HasSubstr("which //a:b_test does not test")));
  tools_.printed = [&] {
    return absl::StrCat("cc_test(\n  args = [", has_it() ? "" : "\"-a\"",
                        "],\n)\n");
  };
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  ExpectEachFailureIsTheResult();
  EXPECT_THAT(ReadFileToString(rule),
              ::absl_testing::IsOkAndHolds("def F(bool a)\n"));
  // A line that cannot be planted is an error here too.
  Write("a/testonly/d.bzl", "");
  EXPECT_THAT(Find(), StatusIs(absl::StatusCode::kInvalidArgument,
                               HasSubstr("does not have")));
  Name("S.New", "a/testonly/none.bzl");
  EXPECT_THAT(Find(), StatusIs(absl::StatusCode::kNotFound));
}

// Such as a program that it runs, or a plugin of one.
TEST_F(FindUnprovenTest, WhatATestUsesFurtherOffCountsIfItChanged) {
  Answer("git diff --name-only",
         {.output = "a/b_test.cc\na/tool.cc\na/testonly/d.cc\n"});
  Write("a/tool.cc", "f(1);\n");
  Write("a/c.cc", "f(1);\n");
  Answer("kind('source file', deps(//a:b_test, 2))",
         {.output = "//a:c.cc\n"});
  Answer("deps(//a:b_test)) ",
         {.output = "//a:c.cc\n//a:tool.cc\n//a:tool_test.cc\n"
                    "//a/testonly:d.cc\n"});
  for (std::string_view file : {"//a:tool.cc", "//a:c.cc"}) {
    Answer(absl::StrCat("same_pkg_direct_rdeps(set(", file, "))"),
           {.output = "//a:tool\n"});
  }
  Answer(" --notool_deps let proofs = ", {});
  EXPECT_THAT(Find(), IsOk());
  EXPECT_THAT(said_, Contains(HasSubstr("other tests of //a:tool.cc")));
  ExpectEachFailureIsTheResult();
  tools_.fails_at = 0;
  // What it uses directly and has its name is nearer.
  said_.clear();
  Answer("kind('source file', deps(//a:b_test, 2))",
         {.output = "//a:b.cc\n//a:c.cc\n"});
  EXPECT_THAT(Find(), IsOk());
  EXPECT_THAT(said_, Contains(HasSubstr("other tests of //a:b.cc")));
}

TEST_F(FindUnprovenTest, FallbackLeavesOutFilesOnlyInTestonlyLibraries) {
  Write("a/helper.cc", kCode);
  Write("a/shared.cc", kCode);
  Answer("git diff --name-only", {.output = "a/b_test.cc\na/gone_test.cc\n"});
  Answer(
      "rdeps(//..., kind('cc_library', "
      "same_pkg_direct_rdeps(set(//a:helper.cc))), 1)",
      {.output = "//a:b_test\n"});
  Answer(
      "rdeps(//..., kind('cc_library', "
      "same_pkg_direct_rdeps(set(//a:shared.cc))), 1)",
      {.output = "//a:b_test\n"});
  Answer(
      "rdeps(//..., kind('cc_library', "
      "same_pkg_direct_rdeps(set(//a:helper.cc //a:shared.cc))), 1)",
      {.output = "//a:b_test\n"});
  Answer(" --notool_deps let proofs = kind(planted_proof_test, rdeps(//..., ",
         {});

  // Helper of a testonly library alone: not judged, and nothing is built.
  Answer("kind('source file', deps(//a:b_test, 2))",
         {.output = "//a:helper.cc\n"});
  Answer("attr(testonly, 1, $libs)", {.output = "//a:helper.cc\n"});
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(IsEmpty()));
  EXPECT_THAT(said_, ElementsAre("not judged, as it uses no code directly: "
                                 "//a:b_test"));
  EXPECT_THAT(tools_.commands, Not(Contains(HasSubstr("bazel build"))));
  EXPECT_THAT(
      tools_.commands,
      Contains(testing::AllOf(HasSubstr("attr(testonly, 1, $libs)"),
                              HasSubstr("$libs - attr(testonly, 1, $libs)"))));

  // A file in both a testonly and a non-testonly library stays; the helper
  // beside it does not.
  said_.clear();
  Answer("kind('source file', deps(//a:b_test, 2))",
         {.output = "//a:helper.cc\n//a:shared.cc\n"});
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(SizeIs(1)));
  EXPECT_THAT(said_, Contains(HasSubstr("other tests of //a:shared.cc")));
  EXPECT_THAT(said_, Not(Contains(HasSubstr("//a:helper.cc"))));
  ExpectEachFailureIsTheResult();
  tools_.fails_at = 0;

  // A testonly file that the range changes is still judged.
  said_.clear();
  tools_.commands.clear();
  Answer("git diff --name-only",
         {.output = "a/helper.cc\na/b_test.cc\na/gone_test.cc\n"});
  Answer("kind('source file', deps(//a:b_test, 2))",
         {.output = "//a:helper.cc\n"});
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(SizeIs(1)));
  EXPECT_THAT(said_, Contains(HasSubstr("other tests of //a:helper.cc")));
  EXPECT_THAT(tools_.commands,
              Not(Contains(HasSubstr("attr(testonly, 1, $libs)"))));

  // A testonly file with the test's name is still judged.
  said_.clear();
  tools_.commands.clear();
  Answer("git diff --name-only", {.output = "a/b_test.cc\na/gone_test.cc\n"});
  Answer("kind('source file', deps(//a:b_test, 2))",
         {.output = "//a:b.cc\n//a:helper.cc\n"});
  Answer("attr(testonly, 1, $libs)", {.output = "//a:b.cc\n//a:helper.cc\n"});
  EXPECT_THAT(Find(), ::absl_testing::IsOkAndHolds(SizeIs(1)));
  EXPECT_THAT(said_, Contains(HasSubstr("other tests of //a:b.cc")));
  EXPECT_THAT(tools_.commands,
              Not(Contains(HasSubstr("attr(testonly, 1, $libs)"))));
}

TEST_F(FindUnprovenTest, WhatNothingNeedsMayBeOutOfReach) {
  // What a query ends with that has a part of the answer.
  constexpr int kInPart = 3;
  Answer("--keep_going --output=label let all = rdeps(//..., ",
         {.exit_code = kInPart,
          .output = "ERROR: no such package '@@far+//'\n//a:b_test\n"});
  EXPECT_THAT(Find(), IsOk());
  EXPECT_THAT(said_, Contains("not all that the project names can be loaded: "
                              "ERROR: no such package '@@far+//'"));
}

TEST_F(FindUnprovenTest, WithoutAVerdictThereIsAnError) {
  Answer("git status", {.output = " M a/b.cc\n"});
  EXPECT_THAT(Find(), StatusIs(absl::StatusCode::kFailedPrecondition));
  Answer("git status", {});
  Answer("git diff", {.exit_code = kGitFailed, .output = "no such base"});
  EXPECT_THAT(Find(), StatusIs(absl::StatusCode::kInternal,
                               HasSubstr("ended with 128: no such base")));
  Answer("git diff", {.output = "a/b.cc\na/b_test.cc\n"});
  Answer("kind('source file'", {.output = "//a:gone.cc\n"});
  Answer("git diff", {.output = "a/gone.cc\na/b_test.cc\n"});
  Answer("set(//a:gone.cc)", {});
  EXPECT_THAT(Find(), StatusIs(absl::StatusCode::kNotFound));
  Answer("git log", {.output = "Catches: a mistake\n"});
  EXPECT_THAT(Find(), StatusIs(absl::StatusCode::kInvalidArgument));
  Answer("git log", {});
  Answer("kind('source file'", {.output = "//a:b.cc\n"});
  Answer("git diff", {.output = "a/b.cc\na/b_test.cc\n"});
  Answer("git diff --unified=0", {.output = "+++ \"a\n"});
  EXPECT_THAT(Find(), StatusIs(absl::StatusCode::kInvalidArgument));
  Answer("git diff --unified=0", {});
  Answer("bazel info", {});
  EXPECT_THAT(Find(), StatusIs(absl::StatusCode::kInternal,
                               HasSubstr("no bazel-testlogs")));
  tools_.tested = {.exit_code = 1, .output = "no such target"};
  EXPECT_THAT(Find(), StatusIs(absl::StatusCode::kInternal,
                               HasSubstr("the tests did not run: no such")));
}

}  // namespace
}  // namespace bedrock
