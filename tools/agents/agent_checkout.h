// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The checkout that an agent works in: the main one, or a worktree of it.
#ifndef BEDROCK_TOOLS_AGENTS_AGENT_CHECKOUT_H_
#define BEDROCK_TOOLS_AGENTS_AGENT_CHECKOUT_H_

#include <string>
#include <string_view>

namespace bedrock {

// `path` without empty, `.` and `..` components, as far as its text says.
std::string NormalPath(std::string_view path);

// `path` seen from `directory`, normalized.
std::string PathFrom(std::string_view directory, std::string_view path);

struct AgentCheckout {
  // Empty if the agent's directory is not known.
  std::string main;
  // Empty for an agent of the main checkout.
  std::string worktree;
};

// The checkout of an agent whose project directory is `project`.
AgentCheckout CheckoutOf(std::string_view project);

// Whether `directory` is in the main checkout and in none of its worktrees.
bool IsInMain(const AgentCheckout &checkout, std::string_view directory);

// Stop at the first Git marker, even if its links are broken.
std::string CheckoutRoot(std::string_view directory);

// The root of the nearest linked worktree, or empty.
std::string WorktreeOf(std::string_view directory);

// Whether `path` is `directory` or below it.
bool IsUnder(std::string_view path, std::string_view directory);

// Whether the agent owns the checkout containing this directory.
bool IsInOwn(const AgentCheckout &checkout, std::string_view directory);

// Whose `directory` is, for a message.
std::string OwnerOf(const AgentCheckout &checkout, std::string_view directory);

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_AGENTS_AGENT_CHECKOUT_H_
