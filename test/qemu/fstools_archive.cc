// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "test/qemu/fstools_archive.h"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/container/btree_set.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/testonly/files.h"
#include "test/qemu/cpio_newc.h"
#include "test/qemu/shared_libraries.h"

namespace dcfs {
namespace {

constexpr std::string_view kPrefix = "opt/fstools";
constexpr std::string_view kToolDirectory = "usr/sbin";
constexpr std::string_view kTools[] = {"mke2fs", "mkfs.xfs", "mkfs.btrfs"};
constexpr std::string_view kLibraryDirectories[] = {"usr/lib/x86_64-linux-gnu",
                                                    "usr/lib"};
constexpr std::string_view kLoader = "ld-linux-x86-64.so.2";

}  // namespace

absl::StatusOr<std::string> FstoolsArchive(std::string_view tree,
                                           std::string_view mke2fs_conf) {
  CpioWriter archive;
  std::vector<LibraryNeed> needs = {
      {.wanter = "the loader", .library = std::string(kLoader)}};
  for (std::string_view tool : kTools) {
    std::string path = absl::StrCat(kToolDirectory, "/", tool);
    ASSIGN_OR_RETURN(std::string contents,
                     ReadFileToString(absl::StrCat(tree, "/", path)));
    archive.AddProgram(absl::StrCat(kPrefix, "/", path), contents);
    RETURN_IF_ERROR(AddNeeds(tool, contents, needs));
  }
  absl::btree_set<std::string> found;
  ASSIGN_OR_RETURN(
      std::vector<SharedLibrary> libraries,
      LibraryClosure(tree, kLibraryDirectories, std::move(needs), found));
  for (const SharedLibrary &library : libraries) {
    archive.AddProgram(absl::StrCat(kPrefix, "/", library.path),
                       library.contents);
  }
  ASSIGN_OR_RETURN(std::string profile, ReadFileToString(mke2fs_conf));
  archive.AddText(absl::StrCat(kPrefix, "/etc/mke2fs.conf"), profile);
  return std::move(archive).Finish();
}

}  // namespace dcfs
