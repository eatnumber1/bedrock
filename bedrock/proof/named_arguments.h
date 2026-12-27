// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_PROOF_NAMED_ARGUMENTS_H_
#define BEDROCK_PROOF_NAMED_ARGUMENTS_H_

#include <initializer_list>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/container/btree_map.h"
#include "absl/status/statusor.h"

namespace bedrock {

// The arguments of a program that a build rule runs: `--NAME=VALUE`, and then
// the rest, from the first that is not one, or after `--`.
struct NamedArguments {
  // The value of `name`, empty if it was not given.
  std::string Get(std::string_view name) const;

  absl::btree_map<std::string, std::string> named;
  std::vector<std::string> rest;
};

// `arguments` is without the program's own name. A name that is not in `known`
// is an error.
absl::StatusOr<NamedArguments> ParseNamedArguments(
    std::span<const std::string> arguments,
    std::initializer_list<std::string_view> known);

}  // namespace bedrock

#endif  // BEDROCK_PROOF_NAMED_ARGUMENTS_H_
