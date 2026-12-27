// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/proof/named_arguments.h"

#include <initializer_list>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "absl/algorithm/container.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/status.h"

namespace bedrock {

std::string NamedArguments::Get(std::string_view name) const {
  auto found = named.find(name);
  return found == named.end() ? "" : found->second;
}

absl::StatusOr<NamedArguments> ParseNamedArguments(
    std::span<const std::string> arguments,
    std::initializer_list<std::string_view> known) {
  NamedArguments parsed;
  while (!arguments.empty()) {
    std::string_view argument = arguments.front();
    if (!absl::ConsumePrefix(&argument, "--")) break;
    arguments = arguments.subspan(1);
    if (argument.empty()) break;
    std::pair<std::string, std::string> sides =
        absl::StrSplit(argument, absl::MaxSplits('=', 1));
    if (!absl::c_linear_search(known, sides.first)) {
      return InvalidArgumentErrorBuilder()
             << "there is no --" << sides.first << "=";
    }
    parsed.named.insert(std::move(sides));
  }
  parsed.rest.assign(arguments.begin(), arguments.end());
  return parsed;
}

}  // namespace bedrock
