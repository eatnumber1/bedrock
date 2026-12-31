// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// One request by curl(1), with its configuration on standard input, so that a
// secret in it is in no argument list and in no environment.
#ifndef BEDROCK_CURL_H_
#define BEDROCK_CURL_H_

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "absl/status/statusor.h"

namespace bedrock {

// `text` as a quoted value of curl's configuration (curl_quote.h); an error,
// which does not show the text, for one with a NUL.
absl::StatusOr<std::string> CurlQuoted(std::string_view text);

struct CurlReply {
  // What curl exited with; nullopt if a signal ended it.
  std::optional<int> exit_status;
  int http_status = 0;  // 0 if there was no reply
  std::string content_type;
  std::string body;
};

// Runs the curl at `path` on `config`, to which this adds the `write-out` that
// reports the status, and reads no other configuration. The child's
// environment is `environment` less SSLKEYLOGFILE: with it set curl writes the
// TLS secrets of the session, what `config` sends among them, to that file.
// The error is that of running curl, not of the request: see the reply.
absl::StatusOr<CurlReply> RunCurl(
    std::string_view path, std::string_view config,
    std::span<const std::pair<std::string, std::string>> environment);

}  // namespace bedrock

#endif  // BEDROCK_CURL_H_
