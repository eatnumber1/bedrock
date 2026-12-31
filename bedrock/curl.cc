// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/curl.h"

// WIFEXITED and WEXITSTATUS: misc-include-cleaner attributes the POSIX macros
// to this C header (docs/style.md, "A POSIX macro").
// NOLINTNEXTLINE(modernize-deprecated-headers): the macros are defined here.
#include <stdlib.h>

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/container/fixed_array.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/types/span.h"
#include "bedrock/curl_quote.h"
#include "bedrock/status.h"
#include "bedrock/subprocess.h"

namespace bedrock {

absl::StatusOr<std::string> CurlQuoted(std::string_view text) {
  absl::FixedArray<char> out(CurlQuotedSize(text.size()));
  std::optional<size_t> size = QuoteForCurl(text, absl::MakeSpan(out));
  if (!size.has_value()) {
    return InvalidArgumentErrorBuilder() << "a value for curl has a NUL";
  }
  return std::string(out.data(), *size);
}

absl::StatusOr<CurlReply> RunCurl(
    std::string_view path, std::string_view config,
    std::span<const std::pair<std::string, std::string>> environment) {
  // -q first: no .curlrc of the user's.
  std::vector<std::string> argv = {"curl", "-q", "--config", "-"};
  std::vector<std::pair<std::string, std::string>> kept;
  for (const auto &[name, value] : environment) {
    if (name != "SSLKEYLOGFILE") kept.emplace_back(name, value);
  }
  // The status and the content type are the last line of the output.
  std::string input =
      absl::StrCat(config, "write-out = \"\\n%{http_code} %{content_type}\"\n");
  // Only the standard output: the standard error stays the caller's.
  ASSIGN_OR_RETURN(ProgramRun run, RunProgram(path, argv, Capture::kStdout,
                                              {.environment = kept,
                                               .replace_environment = true,
                                               .input = input}));
  CurlReply reply;
  if (WIFEXITED(run.wait_status)) {
    reply.exit_status = WEXITSTATUS(run.wait_status);
  }
  size_t newline = run.output.rfind('\n');
  if (newline == std::string::npos) return reply;
  std::string_view last = std::string_view(run.output).substr(newline + 1);
  size_t space = last.find(' ');
  if (space != std::string_view::npos &&
      absl::SimpleAtoi(last.substr(0, space), &reply.http_status)) {
    reply.content_type = std::string(last.substr(space + 1));
  }
  run.output.resize(newline);
  reply.body = std::move(run.output);
  return reply;
}

}  // namespace bedrock
