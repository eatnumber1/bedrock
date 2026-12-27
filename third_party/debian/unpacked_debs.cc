// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "third_party/debian/unpacked_debs.h"

#include <sys/types.h>

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/strip.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/fd.h"
#include "bedrock/whole_file.h"
#include "third_party/debian/rootfs_tree.h"
#include "third_party/debian/tar_entries.h"

namespace dcfs {
namespace {

bool IsBelow(std::string_view name, std::string_view directory) {
  absl::ConsumePrefix(&name, "./");
  return absl::ConsumePrefix(&name, directory) &&
         (name.empty() || name.starts_with('/'));
}

absl::Status AddTar(const std::string &path,
                    std::span<const std::string> exclude, RootfsTree &tree) {
  ASSIGN_OR_RETURN(std::string tar, ReadFileToString(path));
  ASSIGN_OR_RETURN(std::vector<TarEntry> entries, ReadTar(tar));
  for (const TarEntry &entry : entries) {
    if (absl::c_any_of(exclude, [&](std::string_view directory) {
          return IsBelow(entry.name, directory);
        })) {
      continue;
    }
    RETURN_IF_ERROR(tree.Add(entry));
  }
  return absl::OkStatus();
}

// As `chmod u+rwX` makes it.
mode_t UsableMode(const RootfsNode &node) {
  constexpr mode_t kPermissions = 0777;
  constexpr mode_t kOwnerReadsAndWrites = 0600;
  constexpr mode_t kOwnerExecutes = 0100;
  constexpr mode_t kAnyoneExecutes = 0111;
  mode_t mode = (node.mode & kPermissions) | kOwnerReadsAndWrites;
  if (node.kind == TarKind::kDirectory || (mode & kAnyoneExecutes) != 0) {
    mode |= kOwnerExecutes;
  }
  return mode;
}

}  // namespace

absl::Status UnpackDebs(std::span<const std::string> tars,
                        std::span<const std::string> exclude,
                        std::string_view directory) {
  // The time of a directory that no package names: no one reads it.
  constexpr int64_t kEpoch = 0;
  RootfsTree tree(kEpoch);
  for (const std::string &path : tars) {
    RETURN_IF_ERROR(AddTar(path, exclude, tree)).SetPrepend() << path << ": ";
  }
  RETURN_IF_ERROR(tree.WriteTo(directory));
  for (const auto &[path, index] : tree.paths()) {
    const RootfsNode &node = tree.NodeAt(index);
    if (node.kind == TarKind::kSymlink) continue;
    RETURN_IF_ERROR(BackingFchmodat(DirFd::kCwd,
                                    absl::StrCat(directory, "/", path),
                                    UsableMode(node), /*flags=*/0));
  }
  return absl::OkStatus();
}

}  // namespace dcfs
