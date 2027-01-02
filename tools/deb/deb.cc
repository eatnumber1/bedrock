// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/deb/deb.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/container/btree_map.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_split.h"
#include "absl/types/span.h"
#include "bedrock/status.h"
#include "third_party/debian/tar_entries.h"
#include "tools/deb/md5.h"

namespace dcfs {
namespace {

// The time of everything in the package: 2000-01-01 UTC, which other builders
// of packages take too (rules_pkg). GNU tar warns of 1970.
constexpr int64_t kTime = 946684800;
// source: Debian's policy, 10.9, for directories and programs.
constexpr mode_t kDirectoryMode = 0755;
// source: as above, for other files.
constexpr mode_t kControlMode = 0644;
// source: deb-postinst(5): dpkg executes it.
constexpr mode_t kScriptMode = 0755;

// The entries of a tar by their name, so that a directory ("./usr/") comes
// before what is in it.
using Entries = absl::btree_map<std::string, TarEntry>;

absl::Status CheckPath(std::string_view path) {
  std::vector<std::string_view> parts = absl::StrSplit(path, '/');
  // Before the first slash there is nothing, and after it there has to be
  // something.
  // dpkg keeps its lists of files one to a line, and drops spaces at their
  // ends.
  bool is_good =
      parts.size() > 1 && parts.front().empty() &&
      absl::c_none_of(path, absl::ascii_iscntrl) &&
      !absl::EndsWith(path, " ") &&
      absl::c_none_of(absl::MakeConstSpan(parts).subspan(1),
                      [](std::string_view part) {
                        return part.empty() || part == "." || part == "..";
                      });
  if (is_good) return absl::OkStatus();
  return InvalidArgumentErrorBuilder()
         << "Not the path of a file from the root: '" << path << "'";
}

// Adds the directories above `path`, the root included.
void AddParents(std::string_view path, Entries &entries) {
  for (size_t slash = path.find('/'); slash != std::string_view::npos;
       slash = path.find('/', slash + 1)) {
    std::string name = absl::StrCat(".", path.substr(0, slash + 1));
    entries.try_emplace(name, TarEntry{.name = name,
                                       .kind = TarKind::kDirectory,
                                       .mode = kDirectoryMode,
                                       .mtime = kTime,
                                       .contents = {},
                                       .target = {}});
  }
}

// The entries point into `files`.
absl::StatusOr<Entries> EntriesOf(const std::vector<DebFile> &files) {
  Entries entries;
  AddParents("/", entries);
  for (const DebFile &file : files) {
    RETURN_IF_ERROR(CheckPath(file.path));
    AddParents(file.path, entries);
    std::string name = absl::StrCat(".", file.path);
    bool is_new = entries
                      .try_emplace(name, TarEntry{.name = name,
                                                  .kind = TarKind::kFile,
                                                  .mode = file.mode,
                                                  .mtime = kTime,
                                                  .contents = file.contents,
                                                  .target = {}})
                      .second;
    if (!is_new) {
      return InvalidArgumentErrorBuilder() << "Two files at " << file.path;
    }
  }
  for (const DebFile &file : files) {
    if (entries.contains(absl::StrCat(".", file.path, "/"))) {
      return InvalidArgumentErrorBuilder()
             << "Both a file and a directory: " << file.path;
    }
  }
  return entries;
}

absl::StatusOr<std::string> TarOf(const Entries &entries) {
  std::vector<TarEntry> list;
  list.reserve(entries.size());
  for (const auto &[name, entry] : entries) list.push_back(entry);
  return WriteTar(list);
}

// source: deb-substvars(5), Installed-Size: in KiB, each file rounded up, and 1
// for anything else.
uint64_t InstalledSize(const Entries &entries) {
  // source: as above.
  constexpr uint64_t kKibibyte = 1024;
  uint64_t size = 0;
  for (const auto &[name, entry] : entries) {
    size += entry.kind == TarKind::kFile
                ? (entry.contents.size() + kKibibyte - 1) / kKibibyte
                : 1;
  }
  return size;
}

// source: deb822(5): a line that goes on with a field starts with a space, and
// an empty one has a dot. dpkg takes one of spaces for empty.
absl::StatusOr<std::string> FieldText(std::string_view name,
                                      std::string_view value) {
  std::vector<std::string_view> lines = absl::StrSplit(value, '\n');
  if (name.empty() || lines.front().empty()) {
    return InvalidArgumentErrorBuilder()
           << "A control field with no name or no text: '" << name << "'";
  }
  std::string text = absl::StrCat(name, ": ", lines.front(), "\n");
  for (std::string_view line : absl::MakeConstSpan(lines).subspan(1)) {
    absl::StrAppend(&text, " ",
                    absl::StripAsciiWhitespace(line).empty() ? "." : line,
                    "\n");
  }
  return text;
}

absl::StatusOr<std::string> ControlTar(const DebPackage &package,
                                       const Entries &data) {
  std::string control;
  for (const auto &[name, value] : package.fields) {
    ASSIGN_OR_RETURN(std::string text, FieldText(name, value));
    control += text;
  }
  absl::StrAppend(&control, "Installed-Size: ", InstalledSize(data), "\n");

  std::string conffiles;
  for (const std::string &path : package.conffiles) {
    auto entry = data.find(absl::StrCat(".", path));
    if (entry == data.end() || entry->second.kind != TarKind::kFile) {
      return InvalidArgumentErrorBuilder()
             << "No such file for a conffile: " << path;
    }
    absl::StrAppend(&conffiles, path, "\n");
  }

  // Not of a conffile, which is there to be changed: so does dh_md5sums(1).
  std::string sums;
  for (const auto &[name, entry] : data) {
    std::string_view path = std::string_view(name).substr(1);
    if (entry.kind == TarKind::kFile &&
        !absl::c_linear_search(package.conffiles, path)) {
      absl::StrAppend(&sums, Md5Hex(entry.contents), "  ", path.substr(1),
                      "\n");
    }
  }

  std::vector<DebFile> files = {
      {.path = "/control", .mode = kControlMode, .contents = control},
      {.path = "/md5sums", .mode = kControlMode, .contents = sums}};
  if (!conffiles.empty()) {
    files.push_back(
        {.path = "/conffiles", .mode = kControlMode, .contents = conffiles});
  }
  for (const auto &[name, text] : package.scripts) {
    files.push_back({.path = absl::StrCat("/", name),
                     .mode = kScriptMode,
                     .contents = text});
  }
  ASSIGN_OR_RETURN(Entries entries, EntriesOf(files));
  return TarOf(entries);
}

// source: deb(5) and ar(5): a header of 60 bytes. A member of an odd size would
// be padded, but a tar is of whole blocks and the version has four bytes.
std::string ArMember(std::string_view name, std::string_view contents) {
  return absl::StrCat(absl::StrFormat("%-16s%-12d%-6d%-6d%-8s%-10d`\n", name,
                                      kTime, 0, 0, "100644", contents.size()),
                      contents);
}

}  // namespace

absl::StatusOr<std::string> WriteDeb(const DebPackage &package) {
  ASSIGN_OR_RETURN(Entries data, EntriesOf(package.files));
  ASSIGN_OR_RETURN(std::string data_tar, TarOf(data));
  ASSIGN_OR_RETURN(std::string control_tar, ControlTar(package, data));
  // source: ar(5): the size of a member has 10 digits.
  constexpr uint64_t kMostBytes = 9'999'999'999;
  uint64_t size = control_tar.size() + data_tar.size();
  if (size > kMostBytes) return InvalidArgumentErrorBuilder() << "Too large";
  // source: deb(5): these three, in this order.
  return absl::StrCat("!<arch>\n", ArMember("debian-binary", "2.0\n"),
                      ArMember("control.tar", control_tar),
                      ArMember("data.tar", data_tar));
}

}  // namespace dcfs
