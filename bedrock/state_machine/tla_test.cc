// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof: that TLC reads this as it is meant is what the runs of TLC on
// PoolMachine show, and crux was tried on the graph's other reader and gave no
// answer (state_graph_test.cc).
#include "bedrock/state_machine/tla.h"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status_matchers.h"
#include "bedrock/environment.h"
#include "bedrock/state_machine/state_graph.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOkAndHolds;
using ::testing::HasSubstr;
using ::testing::StartsWith;

TEST(TlaTest, HasEachStepAndEachClaim) {
  StateGraph graph = {.states = {{.steps = {{.to = 1, .duty = 1, .name = ""},
                                            {.to = 2, .name = ""}}},
                                 {.steps = {{.to = 0, .duty = 0, .name = ""}}},
                                 {}}};
  std::vector<TlaClaim> claims = {{.kind = TlaClaim::Kind::kAlways,
                                   .name = "Holds",
                                   .first = {},
                                   .then = {true, true, true}},
                                  {.kind = TlaClaim::Kind::kLeadsTo,
                                   .name = "Leads",
                                   .first = {true, false, false},
                                   .then = {false, false, true}},
                                  {.kind = TlaClaim::Kind::kSettles,
                                   .name = "Settles",
                                   .first = {true, true, false},
                                   .then = {false, true, false}}};

  TlaModule tla = TlaOf("small", graph, claims);
  EXPECT_EQ(tla.module, R"(---- MODULE small ----
EXTENDS Naturals
VARIABLE state
Duties == 2
(* From each state, where a step goes and which duty it is. *)
Steps == <<
  {<<2,2>>,<<3,0>>},
  {<<1,1>>},
  {}
>>
Take(duty) == \E step \in Steps[state] :
  step[2] = duty /\ state' = step[1]
Next == \E duty \in 0..Duties : Take(duty)
Spec == state = 1 /\ [][Next]_state
  /\ \A duty \in 1..Duties : WF_state(Take(duty))
Holds_0 == [](state \notin {})
Leads_1 == (state \in {1}) ~> (state \in {3})
Settles_2 == <>[](state \notin {3}) => <>[](state \in {2})
====
)");
  EXPECT_EQ(tla.config, R"(SPECIFICATION Spec
CHECK_DEADLOCK FALSE
PROPERTIES
  Holds_0
  Leads_1
  Settles_2
)");
}

TEST(TlaTest, TheProgramWritesARunOfThePoolOrSaysWhyNot) {
  ASSERT_OK_AND_ASSIGN(auto environment, ReadEnvironment());
  std::string program = environment["POOL_MACHINE_TLA"];
  std::string module = testing::TempDir() + "/pool_shrinks.tla";
  std::string config = testing::TempDir() + "/pool_shrinks.cfg";
  std::vector<std::string> argv = {program, "--run=pool_shrinks",
                                   "--module=" + module, "--config=" + config};
  ASSERT_OK_AND_ASSIGN(ProgramRun run,
                       RunProgram(program, argv, Capture::kOutput));
  EXPECT_EQ(run.wait_status, 0) << run.output;
  EXPECT_THAT(ReadFileToString(module),
              IsOkAndHolds(StartsWith("---- MODULE pool_shrinks ----")));
  EXPECT_THAT(ReadFileToString(config), IsOkAndHolds(HasSubstr("Shrinks")));

  using Refused = std::pair<std::string, std::string_view>;
  for (const auto &[argument, why] :
       {Refused("--run=pool_grows", "no run of the pool is called"),
        Refused("--no_such=flag", "no_such")}) {
    argv = {program, argument};
    ASSERT_OK_AND_ASSIGN(run, RunProgram(program, argv, Capture::kOutput));
    EXPECT_NE(run.wait_status, 0);
    EXPECT_THAT(run.output, HasSubstr(why));
  }
}

}  // namespace
}  // namespace bedrock
