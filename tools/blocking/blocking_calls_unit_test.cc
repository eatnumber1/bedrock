// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include <string>
#include <string_view>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "tools/blocking/blocking_calls.h"
#include "tools/blocking/call_graph.h"

namespace dcfs {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::StatusIs;
using ::testing::ElementsAre;
using ::testing::Field;
using ::testing::HasSubstr;
using ::testing::IsEmpty;

TEST(PlainNameTest, HasNeitherArgumentsNorInlineNamespaces) {
  EXPECT_EQ(PlainName("read"), "read");
  EXPECT_EQ(PlainName("_ZN4absl12lts_202608175Mutex4lockEv"),
            "absl::Mutex::lock");
  EXPECT_EQ(PlainName("_ZNSt3__15mutex4lockEv"), "std::mutex::lock");
  // int bedrock::BlockOnPurpose<dcfs::F(int)::$_0>(...)
  EXPECT_EQ(PlainName("_ZN7bedrock14BlockOnPurposeIiEET_S1_"),
            "bedrock::BlockOnPurpose");
  // dcfs::(anonymous namespace)::F(int)
  EXPECT_EQ(PlainName("_ZN4dcfs12_GLOBAL__N_11FEi"), "dcfs::F");
}

TEST(PlainNameTest, TellsAGlobalFunctionFromOneOfC) {
  EXPECT_EQ(PlainName("log"), "log");
  EXPECT_EQ(PlainName("_Z3logPKc"), "::log");
  // (anonymous namespace)::log(char const*)
  EXPECT_EQ(PlainName("_ZN12_GLOBAL__N_13logEPKc"), "::log");
  // int log<int>(int)
  EXPECT_EQ(PlainName("_Z3logIiEiT_"), "::log");
  EXPECT_EQ(PlainName("_ZTV4time"), "::time");
}

TEST(PlainNameTest, KeepsAnOperator) {
  EXPECT_EQ(PlainName("_Znwm"), "operator new");
  EXPECT_EQ(PlainName("_ZN1AlsEi"), "A::operator<<");
  EXPECT_EQ(PlainName("_ZN1AaaEi"), "A::operator&&");
  EXPECT_EQ(PlainName("_ZNK1AclEv"), "A::operator()");
  EXPECT_EQ(PlainName("_ZN1AptEv"), "A::operator->");
}

TEST(KnownCallsTest, FindsByNameAndByPrefix) {
  KnownCalls known;
  ASSERT_THAT(known.Add("# a comment\n"
                        "\n"
                        "waits|openat\n"
                        "never|getdents64\n"
                        "never|a::*\n"
                        "accept|a::b::*|for a reason\n"
                        "waits|a::b::C\n"),
              IsOk());
  EXPECT_EQ(known.Find("openat"), Waiting::kWaits);
  EXPECT_EQ(known.Find("openat64"), Waiting::kWaits);
  EXPECT_EQ(known.Find("getdents64"), Waiting::kNever);
  EXPECT_EQ(known.Find("getdents"), Waiting::kUnknown);
  EXPECT_EQ(known.Find("a::D"), Waiting::kNever);
  EXPECT_EQ(known.Find("a::b::D"), Waiting::kAccepted);
  EXPECT_EQ(known.Find("a::b::C"), Waiting::kWaits);
}

TEST(KnownCallsTest, ALaterListReplaces) {
  KnownCalls known;
  ASSERT_THAT(known.Add("waits|read"), IsOk());
  ASSERT_THAT(known.Add("accept|read|only from a pipe that is full"), IsOk());
  EXPECT_EQ(known.Find("read"), Waiting::kAccepted);
}

TEST(KnownCallsTest, RefusesALineItDoesNotKnow) {
  for (std::string_view line :
       {"maybe|read", "read", "waits|", "waits|read|a reason", "accept|read",
        "accept|read| ", "never|a*b"}) {
    KnownCalls known;
    EXPECT_THAT(known.Add(line), StatusIs(absl::StatusCode::kInvalidArgument,
                                          HasSubstr(std::string(line))));
  }
}

class FindBlockingCallsTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ASSERT_THAT(known_.Add("waits|read\nnever|strlen\naccept|allowed|why"),
                IsOk());
    graph_.declared = {"read", "strlen", "allowed", "unlisted"};
    graph_.definitions["coroutine"].coroutine = true;
  }
  void Add(const std::string &function, std::string_view uses) {
    graph_.definitions[function].uses.push_back(
        {.name = std::string(uses), .place = function + ".cc:1"});
  }

  CallGraph graph_;
  KnownCalls known_;
};

TEST_F(FindBlockingCallsTest, GivesTheShortestPath) {
  Add("coroutine", "a");
  Add("a", "b");
  Add("b", "c");
  Add("c", "read");
  Add("a", "c");
  BlockingReport report = FindBlockingCalls(graph_, known_);
  EXPECT_EQ(report.coroutines, 1);
  ASSERT_EQ(report.calls.size(), 1);
  EXPECT_EQ(report.calls[0].coroutine, "coroutine");
  EXPECT_EQ(report.calls[0].call, "read");
  EXPECT_THAT(report.calls[0].path,
              ElementsAre("coroutine.cc:1: a", "a.cc:1: c", "c.cc:1: read"));
}

TEST_F(FindBlockingCallsTest, StopsWhereItIsKnownOrAnotherCoroutineBegins) {
  graph_.definitions["other"].coroutine = true;
  Add("coroutine", "allowed");
  Add("coroutine", "strlen");
  Add("coroutine", "other");
  Add("allowed", "read");
  Add("other", "read");
  EXPECT_THAT(FindBlockingCalls(graph_, known_).calls,
              ElementsAre(Field(&BlockingCall::coroutine, "other")));
}

TEST_F(FindBlockingCallsTest, EndsWhereFunctionsCallEachOther) {
  Add("coroutine", "a");
  Add("a", "b");
  Add("b", "a");
  EXPECT_THAT(FindBlockingCalls(graph_, known_).calls, IsEmpty());
}

TEST_F(FindBlockingCallsTest, ReportsAFunctionThatNoListNames) {
  Add("coroutine", "a");
  Add("a", "unlisted");
  Add("a", "a_variable_of_libc");
  Add("no_coroutine", "unlisted");
  BlockingReport report = FindBlockingCalls(graph_, known_);
  EXPECT_THAT(report.calls, IsEmpty());
  ASSERT_EQ(report.unknown.size(), 1);
  EXPECT_THAT(report.unknown[0].path,
              ElementsAre("coroutine.cc:1: a", "a.cc:1: unlisted"));
  EXPECT_THAT(
      ReportText(report),
      HasSubstr("coroutine -> unlisted (not in a list of known calls)\n"));
}

TEST_F(FindBlockingCallsTest, CountsThePointersOfWhatACoroutineReaches) {
  Add("coroutine", "a");
  graph_.definitions["a"].pointer_calls = {"a.cc:2"};
  graph_.definitions["no_coroutine"].pointer_calls = {"b.cc:2"};
  EXPECT_THAT(FindBlockingCalls(graph_, known_).pointer_calls,
              ElementsAre("a.cc:2"));
}

}  // namespace
}  // namespace dcfs
