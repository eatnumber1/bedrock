// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/claude_credit/reply.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "simdjson.h"
#include "tools/claude_credit/credit.h"

namespace bedrock {
namespace {

// The whole number of `object`'s member `name`, if it has one that fits.
std::optional<int64_t> Cents(simdjson::dom::element object,
                             std::string_view name) {
  int64_t cents = 0;
  if (object[name].get_int64().get(cents) != simdjson::SUCCESS) {
    return std::nullopt;
  }
  return cents;
}

// A tranche of the reply, with its time as the reply gives it.
struct Listed {
  std::string_view expires_at;
  int64_t remaining = 0;
  int64_t granted = 0;
};

std::optional<Listed> ReadTranche(simdjson::dom::element object) {
  std::string_view expires_at;
  std::optional<int64_t> remaining =
      Cents(object, "remaining_amount_minor_units");
  std::optional<int64_t> granted = Cents(object, "granted_amount_minor_units");
  if (object["expires_at"].get_string().get(expires_at) != simdjson::SUCCESS ||
      !remaining.has_value() || !granted.has_value()) {
    return std::nullopt;
  }
  return Listed{
      .expires_at = expires_at, .remaining = *remaining, .granted = *granted};
}

ReplyReading Without(CreditProblem problem) {
  return {.reading = {.problem = problem}, .expires_at = ""};
}

}  // namespace

ReplyReading ReadReply(std::string_view body) {
  // The parser and the text have what the times point into.
  simdjson::dom::parser parser;
  simdjson::padded_string text(body);
  simdjson::dom::element reply;
  if (parser.parse(text).get(reply) != simdjson::SUCCESS) {
    return Without(CreditProblem::kReplyShape);
  }
  std::optional<int64_t> purchased =
      Cents(reply, "amount_without_scoped_credits");
  simdjson::dom::array listed;
  if (!purchased.has_value() ||
      reply["promo_tranches"].get_array().get(listed) != simdjson::SUCCESS) {
    return Without(CreditProblem::kReplyShape);
  }
  std::vector<Tranche> tranches;
  std::vector<std::string_view> times;
  for (simdjson::dom::element object : listed) {
    std::optional<Listed> tranche = ReadTranche(object);
    if (!tranche.has_value()) return Without(CreditProblem::kReplyShape);
    std::optional<uint64_t> expires = TimeKey(tranche->expires_at);
    if (!expires.has_value()) return Without(CreditProblem::kExpiryForm);
    tranches.push_back({.expires = *expires,
                        .remaining = tranche->remaining,
                        .granted = tranche->granted});
    times.push_back(tranche->expires_at);
  }
  Reading reading = MakeReading(tranches, *purchased);
  if (reading.problem.has_value()) return Without(*reading.problem);
  std::string expires_at;
  if (reading.first.has_value()) expires_at = times[*reading.first];
  return {.reading = reading, .expires_at = expires_at};
}

}  // namespace bedrock
