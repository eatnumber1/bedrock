// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// calls.txt against tools/style_matchers/blocking_in_coroutine.query, whose
// lists have to be in the query, and against tools/raw_syscalls_names.txt.
#include <string>
#include <string_view>
#include <vector>

#include "absl/base/no_destructor.h"
#include "absl/container/btree_set.h"
#include "absl/status/status_matchers.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "re2/re2.h"
#include "tools/blocking/blocking_calls.h"

namespace dcfs {
namespace {

using ::absl_testing::IsOk;
using ::testing::Contains;
using ::testing::IsEmpty;
using ::testing::Not;

constexpr std::string_view kCalls = "tools/blocking/calls.txt";
constexpr std::string_view kQuery =
    "tools/style_matchers/blocking_in_coroutine.query";

// The names in the query's `let NAME`, without a :: before them.
absl::btree_set<std::string> NamesOf(std::string_view query,
                                     std::string_view let) {
  static const absl::NoDestructor<RE2> kName(R"re("(?:::)?([^"]+)")re");
  absl::btree_set<std::string> names;
  for (std::string_view line : absl::StrSplit(query, '\n')) {
    if (!absl::StartsWith(line, absl::StrCat("let ", let, " "))) {
      continue;
    }
    std::string name;
    while (RE2::FindAndConsume(&line, *kName, &name)) {
      names.insert(name);
    }
  }
  return names;
}

class CallsTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ASSERT_OK_AND_ASSIGN(calls_, ReadFileToString(std::string(kCalls)));
    ASSERT_OK_AND_ASSIGN(query_, ReadFileToString(std::string(kQuery)));
    ASSERT_THAT(known_.Add(calls_), IsOk());
  }

  std::string calls_;
  std::string query_;
  KnownCalls known_;
};

TEST_F(CallsTest, WhatTheMatcherReportsWaits) {
  for (std::string_view let : {"waitsLibc", "waits"}) {
    absl::btree_set<std::string> names = NamesOf(query_, let);
    EXPECT_THAT(names, Not(IsEmpty())) << let;
    for (const std::string &name : names) {
      EXPECT_EQ(known_.Find(name), Waiting::kWaits)
          << name << " is in " << let << " of " << kQuery
          << "; fix: write waits|" << name << " in " << kCalls;
    }
  }
}

TEST_F(CallsTest, AWrapperThatTheMatcherPassesNeverWaits) {
  // The wrappers whose names are no libc function's.
  absl::btree_set<std::string> own = {"fsgid",
                                      "fsuid",
                                      "page_size",
                                      "pthread_sigmask_old",
                                      "setresgid_of_this_thread",
                                      "setresuid_of_this_thread",
                                      "sigaction_handler"};
  absl::btree_set<std::string> names = NamesOf(query_, "neverWaits");
  EXPECT_THAT(names, Not(IsEmpty()));
  for (const std::string &name : names) {
    if (!own.contains(name)) {
      EXPECT_EQ(known_.Find(name), Waiting::kNever)
          << name << " is in neverWaits of " << kQuery << "; fix: write never|"
          << name << " in " << kCalls;
    }
  }
}

// A system call is raw_syscall.query's, so blocking_in_coroutine has the rest.
TEST_F(CallsTest, ALibcFunctionThatWaitsIsInAMatcher) {
  ASSERT_OK_AND_ASSIGN(std::string raw,
                       ReadFileToString("tools/raw_syscalls_names.txt"));
  absl::btree_set<std::string> names = NamesOf(query_, "waitsLibc");
  for (std::string_view line : absl::StrSplit(raw, '\n')) {
    names.emplace(line);
  }
  // No call of ours can name it, or the list of raw calls lacks it.
  absl::btree_set<std::string> unnamed = {"asm syscall", "futex", "flockfile",
                                          "statmount"};
  for (std::string_view line : absl::StrSplit(calls_, '\n')) {
    std::vector<std::string> fields = absl::StrSplit(line, '|');
    if (fields.front() == "waits" && !absl::StrContains(line, "::") &&
        !unnamed.contains(fields.back())) {
      EXPECT_THAT(names, Contains(fields.back()))
          << "fix: add it to waitsLibc of " << kQuery;
    }
  }
}

}  // namespace
}  // namespace dcfs
