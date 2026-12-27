// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "test/qemu/guest_files.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/status.h"
#include "test/qemu/cpio_newc.h"
#include "third_party/debian/tar_entries.h"

namespace dcfs {
namespace {

constexpr unsigned kDirectory = 040755;
constexpr unsigned kExecutable = 0100755;

}  // namespace

absl::StatusOr<std::string> GuestInputsArchive(
    const absl::btree_map<std::string, std::string> &files) {
  absl::btree_set<std::string> directories;
  if (!files.empty()) directories.insert("in");
  for (const auto &[path, contents] : files) {
    std::vector<std::string_view> components = absl::StrSplit(path, '/');
    if (absl::c_any_of(components, [](std::string_view component) {
          return component.empty() || component == "." || component == "..";
        })) {
      return InvalidArgumentErrorBuilder()
             << "not a path below the guest's /in: \"" << path << "\"";
    }
    for (size_t slash = path.find('/'); slash != std::string::npos;
         slash = path.find('/', slash + 1)) {
      directories.insert(absl::StrCat("in/", path.substr(0, slash)));
    }
  }
  std::string archive;
  // In this order a directory comes before what is in it.
  for (const std::string &directory : directories) {
    CpioAddEntry(&archive, directory, kDirectory, "");
  }
  for (const auto &[path, contents] : files) {
    CpioAddEntry(&archive, absl::StrCat("in/", path), kExecutable, contents);
  }
  CpioAddTrailer(&archive);
  return archive;
}

absl::StatusOr<absl::btree_map<std::string, std::string_view>> GuestOutputs(
    std::string_view tar, const absl::btree_set<std::string> &names) {
  ASSIGN_OR_RETURN(std::vector<TarEntry> entries, ReadTar(tar));
  absl::btree_map<std::string, std::string_view> outputs;
  for (const TarEntry &entry : entries) {
    if (entry.kind == TarKind::kDirectory) continue;
    std::string name(absl::StripPrefix(entry.name, "./"));
    if (entry.kind != TarKind::kFile) {
      return InvalidArgumentErrorBuilder()
             << "the guest's /out/" << name
             << " is a link, or has two names: want a regular file with one";
    }
    if (!names.contains(name)) {
      return InvalidArgumentErrorBuilder()
             << "the guest left a file that is not in outs: /out/" << name;
    }
    outputs[name] = entry.contents;
  }
  for (const std::string &name : names) {
    if (!outputs.contains(name)) {
      return NotFoundErrorBuilder() << "the guest made no /out/" << name;
    }
  }
  return outputs;
}

}  // namespace dcfs
