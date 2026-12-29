// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, none tried: crux cannot run RE2, which reads the header
// (stand_ins_test.cc), nor start a program.
#include "bedrock/proof/promise_code.h"

#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/strings/str_cat.h"
#include "bedrock/environment.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;

TEST(PromiseCodeTest, EachPromiseOfAHeaderIsProved) {
  constexpr std::string_view kHeader = R"(
template <auto function>
struct Promise;
// struct Promise<&InAComment> {
template <>
struct Promise<&syscalls::F> {
};
template <> struct Promise< &G > {};
)";
  EXPECT_THAT(PromisedIn(kHeader),
              IsOkAndHolds(ElementsAre("syscalls::F", "G")));
  EXPECT_EQ(PromiseCode(std::vector<std::string>{"a/b.h"},
                        std::vector<std::string>{"syscalls::F", "G"}),
            R"(#include "a/b.h"
#include "bedrock/proof/promised.h"

namespace bedrock {
#ifdef BEDROCK_STAND_INS
template struct StandInFor<&syscalls::F>;
template struct StandInFor<&G>;
#else
[[gnu::used]] void KeepPromises() asm("proof_promises");
void KeepPromises() {
  bool all_kept = true;
  all_kept &= Promised<&syscalls::F>::Keeps();
  all_kept &= Promised<&G>::Keeps();
  SOMETIMES(all_kept);
}
#endif
}  // namespace bedrock
)");
}

TEST(PromiseCodeTest, OneInAnotherFormIsRefusedAndAUseIsNone) {
  for (std::string_view form :
       {"struct Promise<static_cast<int (*)(int)>(&F)> {",
        "struct bedrock::Promise<&F> {", "class Promise<&F> {",
        "struct [[maybe_unused]] Promise<&F> {",
        "struct Promise<&F> final {"}) {
    EXPECT_THAT(PromisedIn(form), StatusIs(absl::StatusCode::kInvalidArgument,
                                           HasSubstr("nothing would prove it")))
        << form;
  }
  EXPECT_THAT(PromisedIn("if (Promise<&F>::Allows(1, 2)) {"),
              IsOkAndHolds(IsEmpty()));
}

TEST(PromiseCodeTest, TheProgramWritesTheCodeOfTheHeadersOrSaysWhyNot) {
  ASSERT_OK_AND_ASSIGN(auto environment, ReadEnvironment());
  std::string program = environment["PROMISE_CODE"];
  std::string header = absl::StrCat(testing::TempDir(), "/b.h");
  std::string output = absl::StrCat(testing::TempDir(), "/promises.cc");
  std::vector<std::string> argv = {program, "--output=" + output,
                                   "a/b.h=" + header};
  ASSERT_THAT(WriteStringToFile(header, "struct Promise<&G> {"), IsOk());
  ASSERT_OK_AND_ASSIGN(ProgramRun run,
                       RunProgram(program, argv, Capture::kOutput));
  EXPECT_EQ(run.wait_status, 0) << run.output;
  EXPECT_THAT(ReadFileToString(output),
              IsOkAndHolds(PromiseCode(std::vector<std::string>{"a/b.h"},
                                       std::vector<std::string>{"G"})));

  struct Refused {
    std::string text;
    std::string argument;
    std::string_view why;
  };
  for (const Refused &refused :
       {Refused{.text = "struct Promise<G> {",
                .argument = "a/b.h=" + header,
                .why = "nothing would prove it"},
        Refused{.text = "struct Promise<&G> {",
                .argument = "=" + header,
                .why = "is not in `hdrs`"},
        Refused{.text = "int G();",
                .argument = "=" + header,
                .why = "no header has a Promise"},
        Refused{.text = "",
                .argument = "a/b.h=/no/such/header",
                .why = "NOT_FOUND"},
        Refused{.text = "", .argument = "--no_such=flag", .why = "no_such"}}) {
    ASSERT_THAT(WriteStringToFile(header, refused.text), IsOk());
    argv = {program, refused.argument};
    ASSERT_OK_AND_ASSIGN(run, RunProgram(program, argv, Capture::kOutput));
    EXPECT_NE(run.wait_status, 0);
    EXPECT_THAT(run.output, HasSubstr(refused.why));
  }
}

}  // namespace
}  // namespace bedrock
