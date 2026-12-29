// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Tests of the environment: the wrappers of bedrock/syscalls_environment.h
// that share a mutex, and the map of them all.
//
// No proof: tried none with crux-llvm, which has no stand-in for the
// environment of glibc, whose own setenv(3) and getenv(3) these tests are
// about, and which runs one thread, so it sees no mutex.
#include "bedrock/environment.h"

#include <cerrno>
#include <optional>
#include <string>
#include <thread>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/strings/str_cat.h"
#include "bedrock/environment_entries.h"
#include "bedrock/status.h"
#include "bedrock/subprocess.h"
#include "bedrock/syscalls_environment.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::testing::Contains;
using ::testing::Optional;

constexpr char kName[] = "BEDROCK_ENVIRONMENT_TEST";

TEST(EnvironmentTest, AVariableIsReadAsItWasLastSet) {
  EXPECT_EQ(syscalls::getenv(kName), std::nullopt);
  ASSERT_THAT(syscalls::setenv(kName, "a=b", /*overwrite=*/false), IsOk());
  EXPECT_THAT(syscalls::getenv(kName), Optional(std::string("a=b")));
  ASSERT_THAT(syscalls::setenv(kName, "kept out", /*overwrite=*/false), IsOk());
  EXPECT_THAT(syscalls::getenv(kName), Optional(std::string("a=b")));
  ASSERT_THAT(syscalls::setenv(kName, "", /*overwrite=*/true), IsOk());
  EXPECT_THAT(syscalls::getenv(kName), Optional(std::string()));
  ASSERT_THAT(syscalls::unsetenv(kName), IsOk());
  EXPECT_EQ(syscalls::getenv(kName), std::nullopt);
}

TEST(EnvironmentTest, ANameThatCannotBeOneIsEinval) {
  EXPECT_EQ(StatusToErrno(syscalls::setenv("A=B", "", /*overwrite=*/true)),
            EINVAL);
  EXPECT_EQ(StatusToErrno(syscalls::unsetenv("")), EINVAL);
}

// The map has what the program set since its start, which /proc/self/environ
// does not show.
TEST(EnvironmentTest, TheMapHasWhatWasSetSinceTheStart) {
  ASSERT_THAT(syscalls::setenv(kName, "a=b", /*overwrite=*/true), IsOk());
  EXPECT_THAT(EnvironmentEntries(), Contains(absl::StrCat(kName, "=a=b")));
  EXPECT_THAT(CallersEnvironment(), Contains(absl::StrCat(kName, "=a=b")));
  auto with = ReadEnvironment();
  ASSERT_TRUE(with.contains(kName));
  EXPECT_EQ(with.at(kName), "a=b");
  ASSERT_THAT(syscalls::unsetenv(kName), IsOk());
  auto without = ReadEnvironment();
  EXPECT_FALSE(without.contains(kName));
}

// One thread adds and removes variables, for which glibc moves the array and
// its entries, while this one reads: a data race under a thread sanitizer if
// any of the four did without the mutex.
TEST(EnvironmentTest, AThreadMayReadWhileAnotherSets) {
  constexpr int kVariables = 500;
  absl::Status changed = absl::OkStatus();
  std::thread writer([&changed] {
    for (int i = 0; i < kVariables; ++i) {
      changed.Update(syscalls::setenv(absl::StrCat(kName, i), "value",
                                      /*overwrite=*/true));
    }
    for (int i = 0; i < kVariables; ++i) {
      changed.Update(syscalls::unsetenv(absl::StrCat(kName, i)));
    }
  });
  for (int i = 0; i < kVariables; ++i) {
    std::optional<std::string> value = syscalls::getenv(absl::StrCat(kName, i));
    if (value.has_value()) EXPECT_EQ(*value, "value");
    EXPECT_FALSE(ReadEnvironment().empty());
  }
  writer.join();
  EXPECT_THAT(changed, IsOk());
}

}  // namespace
}  // namespace bedrock
