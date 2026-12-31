// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Stands in for TLC's `java` in tools/tlc_test_runner_test.cc: prints how it
// was started, then --output, and exits with --status. With --waits, the path
// of a FIFO, it first reads that to its end; with --signal, a signal's number,
// it dies of that.
#include <csignal>
#include <cstddef>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_join.h"
#include "absl/strings/strip.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/testonly/files.h"
#include "tools/script_test.h"

namespace {

struct FakeJava {
  std::string output;
  std::string error;
  std::string waits;
  std::string signal;
  std::string status;
  std::vector<std::string> rest;
};

absl::StatusOr<FakeJava> Parse(std::span<const std::string> args) {
  FakeJava fake;
  for (const std::string &argument : args) {
    std::string_view word = argument;
    if (absl::ConsumePrefix(&word, "--output=")) {
      fake.output = std::string(word);
      continue;
    }
    if (absl::ConsumePrefix(&word, "--error=")) {
      fake.error = std::string(word);
      continue;
    }
    if (absl::ConsumePrefix(&word, "--waits=")) {
      fake.waits = std::string(word);
      continue;
    }
    if (absl::ConsumePrefix(&word, "--signal=")) {
      fake.signal = std::string(word);
      continue;
    }
    if (absl::ConsumePrefix(&word, "--status=")) {
      fake.status = std::string(word);
      continue;
    }
    fake.rest.push_back(argument);
  }
  return fake;
}

// The status to exit with, for the arguments `args`.
absl::StatusOr<int> Run(std::span<const std::string> args) {
  ASSIGN_OR_RETURN(FakeJava fake, Parse(args));
  ASSIGN_OR_RETURN(std::vector<std::string> names, dcfs::ListDirectory("."));
  absl::PrintF("ARGS: %s\n", absl::StrJoin(fake.rest, " "));
  absl::PrintF("TMPDIR: %s\n", dcfs::ScriptEnv("TMPDIR"));
  absl::PrintF("FILES: %s\n", absl::StrJoin(names, " "));
  absl::PrintF("%s\n", fake.output);
  if (std::fflush(stdout) != 0) {
    return dcfs::InternalErrorBuilder() << "cannot print";
  }
  absl::FPrintF(stderr, "%s", fake.error);
  if (!fake.waits.empty()) {
    RETURN_IF_ERROR(dcfs::ReadFileToString(fake.waits).status());
  }
  int signal = 0;
  if (absl::SimpleAtoi(fake.signal, &signal) && std::raise(signal) != 0) {
    return dcfs::InternalErrorBuilder() << "cannot raise " << signal;
  }
  int status = 0;
  if (!fake.status.empty() && !absl::SimpleAtoi(fake.status, &status)) {
    return dcfs::InvalidArgumentErrorBuilder() << "no status: " << fake.status;
  }
  return status;
}

}  // namespace

// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc can escape.
int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  // No test expects this status.
  constexpr int kBroken = 99;
  std::span<char *absl_nonnull> words =
      dcfs::SpanOf(argv, static_cast<size_t>(argc));
  std::vector<std::string> args(words.begin() + 1, words.end());
  absl::StatusOr<int> status = Run(args);
  if (!status.ok()) {
    absl::FPrintF(stderr, "fake_java: %s\n", status.status().ToString());
    return kBroken;
  }
  return *status;
}
