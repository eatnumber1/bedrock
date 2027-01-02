// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The program itself, with LLVM's own programs and a script in place of
// crux-llvm. No proof, none tried: it starts processes and prints.
// //test/redundant_tests:planted_proof_run_test runs it with a real proof.
#include <stdlib.h>  // NOLINT(modernize-deprecated-headers): include-cleaner finds WEXITSTATUS here

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/status/status_macros.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/substitute.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "bedrock/testonly/test_argument.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::testing::AllOf;
using ::testing::HasSubstr;
using ::testing::Not;

using Variables = std::vector<std::pair<std::string, std::string>>;

struct Ended {
  int code = 0;
  std::string output;
};

// chosen: more than tools/redundant_tests ever plants, so in a run of its
// without a mistake the program has none either.
constexpr int kMistake = 123456;

// It has a switch of the mistake $0.
constexpr std::string_view kModule =
    "define weak i32 @PlantedInProof_(i32 noundef %0) {\n"
    "  %2 = icmp eq i32 %0, 1234567890\n"
    "  %3 = zext i1 %2 to i32\n"
    "  ret i32 %3\n"
    "}\n"
    "define i32 @f() {\n"
    "  %1 = call i32 @PlantedInProof_(i32 noundef $0)\n"
    "  ret i32 %1\n"
    "}\n";

// What crux-llvm writes of a proof that holds.
constexpr std::string_view kProved =
    "echo '[Crux] Total paths explored: 4\n[Crux]   Total: 3\n"
    "[Crux]   Proved: 3\n[Crux]   Disproved: 0\n[Crux]   Incomplete: 0\n"
    "[Crux]   Unknown: 0\n[Crux] Overall status: Valid.'";

// And of one that comes to its end "vacuity-accept" (verdict.h, JudgeEnds).
constexpr std::string_view kComesToItsEnd =
    "echo '[Crux]   Total: 3\n[Crux]   Proved: 2\n[Crux]   Disproved: 1\n"
    "[Crux]   Incomplete: 0\n[Crux]   Unknown: 0\n"
    "[Crux]   vacuity-accept:0:0: error: in main\n"
    "[Crux] Overall status: Invalid.'; exit 1";

class PlantedProofMainTest : public ::testing::Test {
 protected:
  void SetUp() override {
    dis_ = TestArgument("llvm_dis");
    as_ = TestArgument("llvm_as");
    MakeModule(mistake_);
  }

  // Makes `module_`, with the switch of the mistake `number`.
  void MakeModule(int number) {
    std::string text = absl::StrCat(testing::TempDir(), "/module.ll");
    ASSERT_THAT(WriteStringToFile(text, absl::Substitute(kModule, number)),
                ::absl_testing::IsOk());
    std::vector<std::string> argv = {as_, text, "-o", module_};
    ASSERT_OK_AND_ASSIGN(ProgramRun made,
                         RunProgram(as_, argv, Capture::kOutput));
    ASSERT_EQ(made.wait_status, 0) << made.output;
  }

  // The arguments of a proof that ends as `script` does.
  std::vector<std::string> WordsOf(std::string_view script) const {
    return {"p_test",     "valid", dis_,      as_,  module_,
            "--limit=1m", "--",    "/bin/sh", "-c", std::string(script),
            module_};
  }

  // Runs the program with the mistake `mistake_`, unless `arguments` or
  // `variables` say otherwise. With `without` it has no variable of that
  // name, and then none but TEST_TMPDIR and TEST_RUN_NUMBER.
  absl::StatusOr<Ended> RunMain(const std::vector<std::string> &words,
                                const std::vector<std::string> &arguments = {},
                                const Variables &variables = {},
                                std::string_view without = {}) const {
    std::string program = "bedrock/proof/planted_proof_main";
    std::vector<std::string> all_arguments = {program};
    all_arguments.insert(all_arguments.end(), words.begin(), words.end());
    if (arguments.empty()) {
      all_arguments.push_back(absl::StrCat("--planted_numbers=,", mistake_));
    } else {
      all_arguments.insert(all_arguments.end(), arguments.begin(),
                           arguments.end());
    }
    Variables all = {{"TEST_TMPDIR", testing::TempDir()},
                     {"TEST_RUN_NUMBER", "1"}};
    all.insert(all.end(), variables.begin(), variables.end());
    std::erase_if(all, [without](const auto &variable) {
      return variable.first == without;
    });
    ASSIGN_OR_RETURN(ProgramRun run,
                     RunProgram(program, all_arguments, Capture::kOutput,
                                {.environment = all,
                                 .replace_environment = !without.empty()}));
    return Ended{.code = WEXITSTATUS(run.wait_status), .output = run.output};
  }

  void ExpectError(const std::vector<std::string> &words,
                   const std::vector<std::string> &arguments = {},
                   const Variables &variables = {},
                   std::string_view without = {}) const {
    ASSERT_OK_AND_ASSIGN(Ended ended,
                         RunMain(words, arguments, variables, without));
    EXPECT_EQ(ended.code, 2) << ended.output;
    // It is no end of the proof.
    EXPECT_THAT(ended.output, Not(HasSubstr("] Proof.p_test (")));
  }

  std::string module_ = absl::StrCat(testing::TempDir(), "/module.bc");
  // The mistake that this test runs with, when tools/redundant_tests runs it:
  // then the program has that one too.
  int mistake_ = kMistake;
  std::string dis_;
  std::string as_;
};

TEST_F(PlantedProofMainTest, SaysHowTheProofEndsWithTheMistake) {
  ASSERT_OK_AND_ASSIGN(Ended holds, RunMain(WordsOf(kProved)));
  EXPECT_EQ(holds.code, 0);
  EXPECT_THAT(holds.output,
              AllOf(testing::StartsWith("[ RUN      ] Proof.p_test\n"),
                    HasSubstr("proved 3"),
                    testing::EndsWith("[       OK ] Proof.p_test (0 ms)\n")));
  ASSERT_OK_AND_ASSIGN(Ended fails, RunMain(WordsOf("exit 1")));
  EXPECT_EQ(fails.code, 1);
  EXPECT_THAT(fails.output,
              testing::EndsWith("[  FAILED  ] Proof.p_test (0 ms)\n"));
  // Without a run number it is the first run.
  ASSERT_OK_AND_ASSIGN(Ended first,
                       RunMain(WordsOf(kProved), {}, {}, "TEST_RUN_NUMBER"));
  EXPECT_EQ(first.code, 0) << first.output;
  EXPECT_THAT(first.output, HasSubstr("proved 3"));
  // A proof with ends has to come to them.
  std::vector<std::string> words = WordsOf(kComesToItsEnd);
  words[1] = "merged";
  ASSERT_OK_AND_ASSIGN(Ended unnamed, RunMain(words));
  EXPECT_EQ(unnamed.code, 1) << unnamed.output;
  words.emplace_back("--end=vacuity-accept");
  ASSERT_OK_AND_ASSIGN(Ended named, RunMain(words));
  EXPECT_EQ(named.code, 0) << named.output;
  words.emplace_back("--end=vacuity-refuse");
  ASSERT_OK_AND_ASSIGN(Ended missing, RunMain(words));
  EXPECT_EQ(missing.code, 1) << missing.output;
}

TEST_F(PlantedProofMainTest, WithoutTheMistakeOrForTheListTheProofDoesNotRun) {
  int other = mistake_ + 1;
  MakeModule(other);
  std::string listed =
      absl::Substitute("Proof.p_test has the mistakes: $0\n", other);
  for (const auto &[arguments, said] :
       {std::pair(std::vector<std::string>{},
                  std::string("[ RUN      ] Proof.p_test\n")),
        std::pair(std::vector<std::string>{"--planted_list=1"}, listed)}) {
    ASSERT_OK_AND_ASSIGN(Ended ended, RunMain(WordsOf("echo ran"), arguments));
    EXPECT_EQ(ended.code, 0);
    EXPECT_THAT(ended.output, AllOf(HasSubstr(said), Not(HasSubstr("ran"))));
  }
}

TEST_F(PlantedProofMainTest, AnErrorIsNoEndOfTheProof) {
  ExpectError({});
  std::vector<std::string> words = WordsOf("exit 0");
  ExpectError(words, {}, {{"TEST_RUN_NUMBER", "x"}});
  std::vector<std::string> no_module = words;
  absl::c_replace(no_module, module_, std::string("/gone"));
  ExpectError(no_module);
  std::vector<std::string> no_limit = words;
  absl::c_replace(no_limit, std::string("--limit=1m"),
                  std::string("--limit=x"));
  ExpectError(no_limit);
  // The place to build is not a directory.
  std::string scratch = absl::StrCat(testing::TempDir(), "/planted.bc.build");
  RemoveAll(scratch);
  ASSERT_THAT(WriteStringToFile(scratch, ""), ::absl_testing::IsOk());
  // Without a number the proof runs too.
  ExpectError(words, {"--planted_numbers="});
  ExpectError(words, {"--planted_numbers=,1,", "--planted_numbers=,2,"});
  ExpectError(words, {}, {}, "TEST_TMPDIR");
  RemoveAll(scratch);
}

}  // namespace
}  // namespace bedrock
