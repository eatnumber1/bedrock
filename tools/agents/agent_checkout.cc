// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/agents/agent_checkout.h"

#include <fcntl.h>
#include <sys/stat.h>

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/fd.h"
#include "bedrock/status.h"
#include "bedrock/syscalls.h"
#include "bedrock/whole_file.h"

namespace bedrock {

std::string NormalPath(std::string_view path) {
  std::string_view root = path.starts_with('/') ? "/" : "";
  std::vector<std::string_view> parts;
  for (std::string_view part : absl::StrSplit(path, '/', absl::SkipEmpty())) {
    if (part == ".") continue;
    bool goes_up = part == "..";
    if (goes_up && !parts.empty() && parts.back() != "..") {
      parts.pop_back();
    } else if (!goes_up || root.empty()) {
      parts.push_back(part);
    }
  }
  std::string normal = absl::StrCat(root, absl::StrJoin(parts, "/"));
  return normal.empty() ? "." : normal;
}

std::string PathFrom(std::string_view directory, std::string_view path) {
  if (path.starts_with('/')) return NormalPath(path);
  return NormalPath(absl::StrCat(directory, "/", path));
}

namespace {

// A path in a Git administrative file is relative to its containing directory.
std::string GitPath(std::string_view directory, std::string_view file,
                    std::string_view prefix = "") {
  auto line = ReadFileToString(absl::StrCat(directory, "/", file));
  if (!line.ok()) {
    LogIfFailed(line, "the Git administrative path");
    return "";
  }
  std::string_view path = *line;
  if (!absl::ConsumeSuffix(&path, "\n") ||
      !absl::ConsumePrefix(&path, prefix) || path.empty() ||
      absl::StrContains(path, '\n')) {
    return "";
  }
  // Resolve symlinks before .., as the hook does with cd -P.
  std::string absolute = path.starts_with('/')
                             ? std::string(path)
                             : absl::StrCat(directory, "/", path);
  // Resolve the backlink's directory, never an alternate name for the file.
  std::string_view target = absolute;
  if (file == "gitdir" && !absl::ConsumeSuffix(&target, "/.git")) return "";
  auto physical = syscalls::realpath(target);
  return physical.ok() ? *physical : "";
}

}  // namespace

AgentCheckout CheckoutOf(std::string_view project) {
  if (project.empty()) return {};
  auto physical = syscalls::realpath(project);
  if (!physical.ok()) {
    LogIfFailed(physical, "the physical checkout path");
    return {};
  }
  const std::string &root = *physical;
  auto marker =
      BackingFstatat(DirFd::kCwd, root + "/.git", AT_SYMLINK_NOFOLLOW);
  if (!marker.ok()) {
    LogIfFailed(marker, "the checkout identity");
    return {};
  }
  if (S_ISDIR(marker->st_mode)) {
    return {.main = root, .worktree = ""};
  }
  if (!S_ISREG(marker->st_mode)) return {};
  std::string admin = GitPath(root, ".git", "gitdir: ");
  if (!admin.empty()) {
    std::string common = GitPath(admin, "commondir");
    if (common.ends_with("/.git") &&
        admin.substr(0, admin.rfind('/')) == common + "/worktrees" &&
        GitPath(admin, "gitdir") == root) {
      return {.main = common.substr(0, common.rfind('/')), .worktree = root};
    }
  }
  return {};
}

std::string CheckoutRoot(std::string_view directory) {
  while (directory.starts_with('/') && directory.size() > 1) {
    if (BackingFstatat(DirFd::kCwd, absl::StrCat(directory, "/.git"),
                       AT_SYMLINK_NOFOLLOW)
            .ok()) {
      return std::string(directory);
    }
    directory = directory.substr(0, directory.rfind('/'));
  }
  return "";
}

std::string WorktreeOf(std::string_view directory) {
  return CheckoutOf(CheckoutRoot(directory)).worktree;
}

bool IsUnder(std::string_view path, std::string_view directory) {
  return absl::ConsumePrefix(&path, directory) &&
         (path.empty() || path.starts_with('/'));
}

bool IsInMain(const AgentCheckout &checkout, std::string_view directory) {
  auto physical = syscalls::realpath(directory);
  std::string_view path =
      physical.ok() ? std::string_view(*physical) : directory;
  if (checkout.main.empty() || !IsUnder(path, checkout.main)) return false;
  // Only a verified checkout can exempt a directory under main from the Bazel
  // rule.
  std::string root = CheckoutRoot(path);
  return root == checkout.main || CheckoutOf(root).main.empty();
}

bool IsInOwn(const AgentCheckout &checkout, std::string_view directory) {
  if (checkout.worktree.empty()) {
    return !checkout.main.empty() && CheckoutRoot(directory) == checkout.main;
  }
  return WorktreeOf(directory) == checkout.worktree;
}

std::string OwnerOf(const AgentCheckout &checkout, std::string_view directory) {
  std::string root = WorktreeOf(directory);
  if (!root.empty()) return root.substr(root.rfind('/') + 1);
  if (!checkout.main.empty() && CheckoutRoot(directory) == checkout.main) {
    return "the main checkout";
  }
  return absl::StrCat("no worktree (working directory ", directory, ")");
}

}  // namespace bedrock
