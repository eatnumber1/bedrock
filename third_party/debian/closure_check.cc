// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "third_party/debian/closure_check.h"

#include <elf.h>
#include <fcntl.h>
#include <sys/stat.h>

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/strings/str_split.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/fd.h"
#include "bedrock/status.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/files.h"
#include "third_party/debian/elf_structure.h"
#include "tools/script_test.h"

namespace dcfs {
namespace {

constexpr std::string_view kLoader =
    "usr/lib/x86_64-linux-gnu/ld-linux-x86-64.so.2";
constexpr std::string_view kLibraryDirectories[] = {"usr/lib/x86_64-linux-gnu",
                                                    "usr/lib"};
constexpr std::string_view kArrow = "=>";
constexpr std::string_view kElfMagic(ELFMAG, SELFMAG);
// What ld.so exits with when it cannot load the program (glibc's rtld).
constexpr int kLoaderFailed = 127;

struct Listing {
  int exit_code = 0;
  std::vector<std::string> lines;
};

absl::StatusOr<Listing> List(std::string_view tree, std::string_view program,
                             const std::vector<std::string> &extra_dirs) {
  std::string loader = absl::StrCat(tree, "/", kLoader);
  absl::StatusOr<struct stat> there = syscalls::stat(loader);
  if (absl::IsNotFound(there.status())) {
    return Listing{.exit_code = kLoaderFailed,
                   .lines = {absl::StrCat("the tree has no loader ", kLoader)}};
  }
  RETURN_IF_ERROR(there.status());
  std::vector<std::string> directories;
  for (std::string_view directory : kLibraryDirectories) {
    directories.push_back(absl::StrCat(tree, "/", directory));
  }
  for (const std::string &directory : extra_dirs) {
    directories.push_back(absl::StrCat(tree, "/", directory));
  }
  std::vector<std::pair<std::string, std::string>> environment = {
      {"LC_ALL", "C"}};
  ScriptOptions options;
  options.environment = environment;
  options.replace_environment = true;
  ASSIGN_OR_RETURN(ScriptOutcome run,
                   RunScript(loader,
                             {"--library-path", absl::StrJoin(directories, ":"),
                              "--list", absl::StrCat(tree, "/", program)},
                             options));
  return Listing{.exit_code = run.exit_code,
                 .lines = absl::StrSplit(run.output, '\n', absl::SkipEmpty())};
}

// Where a `name => /path (0x...)` line says the library is; empty for a line
// that has none.
std::string_view ResolvedPath(std::string_view line) {
  size_t arrow = line.find(kArrow);
  if (arrow == std::string_view::npos) return "";
  std::string_view where = line.substr(arrow + kArrow.size());
  where = where.substr(0, where.find('('));
  return absl::StripAsciiWhitespace(where);
}

// Whether the link at `relative` in `tree` is how a sandbox stages the tree:
// an absolute link to the same relative path in the real tree. A link the
// tree itself holds (an alias of a program or a library) is not, where the
// tree's files are real; a sandbox may stage such an alias the same way, and
// then the file it names is checked twice, which passes nothing it fails.
bool IsStagingLink(std::string_view tree, std::string_view relative) {
  absl::StatusOr<std::string> target =
      syscalls::readlink(absl::StrCat(tree, "/", relative));
  return target.ok() && target->starts_with('/') &&
         absl::EndsWith(*target, absl::StrCat("/", relative));
}

// Whether `relative` in `tree` is a regular file, and not an alias of one.
absl::StatusOr<bool> IsOwnFile(std::string_view tree,
                               std::string_view relative) {
  std::string path = absl::StrCat(tree, "/", relative);
  ASSIGN_OR_RETURN(struct stat itself,
                   BackingFstatat(DirFd::kCwd, path, AT_SYMLINK_NOFOLLOW));
  if (!S_ISLNK(itself.st_mode)) return S_ISREG(itself.st_mode);
  if (!IsStagingLink(tree, relative)) return false;
  ASSIGN_OR_RETURN(struct stat staged, syscalls::stat(path));
  return S_ISREG(staged.st_mode);
}

}  // namespace

absl::StatusOr<bool> NeedsLoader(std::string_view path) {
  ASSIGN_OR_RETURN(std::string elf, ReadFileToString(path));
  if (!elf.starts_with(kElfMagic)) {
    return InvalidArgumentErrorBuilder() << path << " is not ELF";
  }
  ASSIGN_OR_RETURN(Elf64_Ehdr header, ElfStructureAt<Elf64_Ehdr>(elf, 0));
  if (header.e_ident[EI_CLASS] != ELFCLASS64) {
    return InvalidArgumentErrorBuilder() << path << " is not ELF64";
  }
  for (size_t i = 0; i < header.e_phnum; ++i) {
    ASSIGN_OR_RETURN(Elf64_Phdr program,
                     ElfStructureAt<Elf64_Phdr>(
                         elf, header.e_phoff + (i * header.e_phentsize)));
    if (program.p_type == PT_INTERP || program.p_type == PT_DYNAMIC) {
      return true;
    }
  }
  return false;
}

absl::StatusOr<std::vector<std::string>> Libraries(
    std::string_view tree, std::string_view program,
    const std::vector<std::string> &extra_dirs) {
  ASSIGN_OR_RETURN(Listing listing, List(tree, program, extra_dirs));
  std::string prefix = absl::StrCat(tree, "/");
  std::vector<std::string> found;
  for (const std::string &line : listing.lines) {
    std::string_view where = ResolvedPath(line);
    if (where.starts_with(prefix)) {
      found.emplace_back(where.substr(prefix.size()));
    }
  }
  return found;
}

absl::StatusOr<std::vector<std::string>> Problems(
    std::string_view tree, std::string_view program,
    const std::vector<std::string> &extra_dirs) {
  std::vector<std::string> problems;
  ASSIGN_OR_RETURN(bool dynamic, NeedsLoader(absl::StrCat(tree, "/", program)));
  if (!dynamic) return problems;
  ASSIGN_OR_RETURN(Listing listing, List(tree, program, extra_dirs));
  std::string prefix = absl::StrCat(tree, "/");
  for (const std::string &line : listing.lines) {
    std::string_view where = ResolvedPath(line);
    if (absl::StrContains(line, "not found")) {
      problems.push_back(absl::StrCat(program, ": ", line));
    } else if (!where.empty() && !where.starts_with(prefix)) {
      problems.push_back(
          absl::StrCat(program, ": resolves outside the tree: ", line));
    }
  }
  if (listing.exit_code != 0 && problems.empty()) {
    problems.push_back(absl::StrCat(program, ": ld.so --list exited ",
                                    listing.exit_code, ": ",
                                    absl::StrJoin(listing.lines, " | ")));
  }
  return problems;
}

absl::StatusOr<std::vector<std::string>> ElfPrograms(std::string_view tree) {
  std::vector<std::string> programs;
  for (std::string_view directory : {"usr/bin", "usr/sbin"}) {
    absl::StatusOr<std::vector<std::string>> names =
        ListDirectory(absl::StrCat(tree, "/", directory));
    if (absl::IsNotFound(names.status())) continue;
    RETURN_IF_ERROR(names.status());
    for (const std::string &name : *names) {
      std::string relative = absl::StrCat(directory, "/", name);
      ASSIGN_OR_RETURN(bool own, IsOwnFile(tree, relative));
      if (!own) continue;
      ASSIGN_OR_RETURN(std::string file,
                       ReadFileToString(absl::StrCat(tree, "/", relative)));
      if (file.starts_with(kElfMagic)) programs.push_back(relative);
    }
  }
  absl::c_sort(programs);
  return programs;
}

absl::StatusOr<std::vector<std::string>> SharedObjects(std::string_view tree,
                                                       std::string_view spec) {
  size_t at = spec.find('@');
  bool recursive = at == std::string_view::npos;
  std::string_view directory = spec.substr(0, at);
  std::string_view prefix = recursive ? "" : spec.substr(at + 1);
  std::string root = absl::StrCat(tree, "/", directory);
  std::vector<std::string> paths;
  if (recursive) {
    ASSIGN_OR_RETURN(paths, ListTree(root));
  } else {
    ASSIGN_OR_RETURN(std::vector<std::string> names, ListDirectory(root));
    for (const std::string &name : names) {
      paths.push_back(absl::StrCat(root, "/", name));
    }
  }
  std::vector<std::string> found;
  for (std::string_view path : paths) {
    std::string_view name = path.substr(path.rfind('/') + 1);
    if (!absl::StrContains(name, ".so") || !name.starts_with(prefix)) continue;
    std::string relative(path.substr(tree.size() + 1));
    ASSIGN_OR_RETURN(bool own, IsOwnFile(tree, relative));
    if (own) found.push_back(relative);
  }
  absl::c_sort(found);
  return found;
}

}  // namespace dcfs
