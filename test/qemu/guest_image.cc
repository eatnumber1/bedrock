// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "test/qemu/guest_image.h"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/container/btree_set.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/status.h"
#include "bedrock/testonly/files.h"
#include "test/qemu/cpio_newc.h"
#include "test/qemu/shared_libraries.h"

namespace dcfs {
namespace {

constexpr std::string_view kLibraries = "usr/lib/x86_64-linux-gnu";
constexpr std::string_view kLibraryDirectories[] = {"lib/x86_64-linux-gnu",
                                                    kLibraries};

class ImageMaker {
 public:
  explicit ImageMaker(const GuestImageParts &parts) : parts_(parts) {}

  absl::StatusOr<std::string> Make() &&;

 private:
  void AddCommonParts();
  // Adds a file once: two for one path are an error.
  absl::Status AddFile(std::string_view place, std::string_view contents);
  // Adds the file at `path`, with its libraries from `tree`.
  absl::Status AddWithLibraries(std::string_view place, const std::string &path,
                                std::string_view tree);
  absl::Status AddPrograms();

  const GuestImageParts &parts_;
  CpioWriter archive_;
  absl::btree_set<std::string> places_;
  absl::btree_set<std::string> libraries_;
};

void ImageMaker::AddCommonParts() {
  for (std::string_view directory :
       {"bin", "dev", "proc", "sys", "tests", "tmp"}) {
    archive_.AddDirectory(directory);
  }
  for (const std::string &directory : parts_.directories) {
    archive_.AddDirectory(directory);
  }
  archive_.AddLink("bin/sh", "busybox");
  // A program names its loader /lib64/ld-linux-x86-64.so.2 and glibc looks in
  // /lib/x86_64-linux-gnu; the sysroot and a Debian tree have both in usr/lib.
  archive_.AddLink("lib", "usr/lib");
  archive_.AddLink("lib64", "usr/lib64");
  archive_.AddLink("usr/lib64/ld-linux-x86-64.so.2",
                   "../lib/x86_64-linux-gnu/ld-linux-x86-64.so.2");
  archive_.AddDirectory("usr/lib");
}

absl::Status ImageMaker::AddFile(std::string_view place,
                                 std::string_view contents) {
  if (!places_.emplace(place).second) {
    return InvalidArgumentErrorBuilder()
           << "two files for /" << place << " of the image";
  }
  archive_.AddProgram(place, contents);
  return absl::OkStatus();
}

absl::Status ImageMaker::AddWithLibraries(std::string_view place,
                                          const std::string &path,
                                          std::string_view tree) {
  ASSIGN_OR_RETURN(std::string contents, ReadFileToString(path));
  RETURN_IF_ERROR(AddFile(place, contents));
  std::vector<LibraryNeed> needs;
  RETURN_IF_ERROR(AddNeeds(place, contents, needs));
  ASSIGN_OR_RETURN(
      std::vector<SharedLibrary> libraries,
      LibraryClosure(tree, kLibraryDirectories, std::move(needs), libraries_));
  for (const SharedLibrary &library : libraries) {
    std::string name = library.path.substr(library.path.rfind('/') + 1);
    RETURN_IF_ERROR(
        AddFile(absl::StrCat(kLibraries, "/", name), library.contents));
  }
  return absl::OkStatus();
}

// The programs of the test and /programs, what guest/init knows of them: a line
// `program NAME` for each, and `link PATH NAME` for each link.
absl::Status ImageMaker::AddPrograms() {
  std::string list;
  for (const auto &[place, path] : parts_.programs) {
    RETURN_IF_ERROR(AddWithLibraries(place, path, parts_.sysroot));
    absl::StrAppend(&list, "program ", place.substr(place.rfind('/') + 1),
                    "\n");
  }
  for (const auto &[place, name] : parts_.links) {
    std::string program = absl::StrCat("bin/", name);
    if (!places_.contains(program)) {
      return InvalidArgumentErrorBuilder()
             << "a link /" << place << " to " << name << ", which is not in "
             << "/bin";
    }
    archive_.AddLink(place, absl::StrCat("/", program));
    absl::StrAppend(&list, "link ", place, " ", name, "\n");
  }
  archive_.AddText("programs", list);
  return absl::OkStatus();
}

absl::StatusOr<std::string> ImageMaker::Make() && {
  AddCommonParts();
  for (const auto &[place, path] : parts_.files) {
    RETURN_IF_ERROR(AddWithLibraries(place, path, parts_.sysroot));
  }
  for (const auto &[place, text] : parts_.texts) archive_.AddText(place, text);
  RETURN_IF_ERROR(AddPrograms());
  for (const auto &[place, tree] : parts_.debian_programs) {
    RETURN_IF_ERROR(
        AddWithLibraries(place, absl::StrCat(tree, "/", place), tree));
  }
  return std::move(archive_).Finish();
}

}  // namespace

absl::StatusOr<std::string> GuestImage(const GuestImageParts &parts) {
  return ImageMaker(parts).Make();
}

}  // namespace dcfs
