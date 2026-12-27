// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "test/qemu/shared_libraries.h"

#include <elf.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/container/btree_set.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/testonly/files.h"

namespace dcfs {
namespace {

// The `index`th T of the table at `offset` in `file`.
template <typename T>
absl::StatusOr<T> TableEntry(std::string_view file, uint64_t offset,
                             uint64_t index) {
  if (offset > file.size() || index >= (file.size() - offset) / sizeof(T)) {
    return InvalidArgumentErrorBuilder() << "an ELF table past the file's end";
  }
  return Load<T>(
      std::span<const char>(file).subspan(offset + (index * sizeof(T))));
}

bool IsElf64(std::string_view file) {
  return file.size() >= sizeof(Elf64_Ehdr) && file.starts_with(ELFMAG) &&
         file[EI_CLASS] == ELFCLASS64;
}

// The string that starts at `start` of `file`.
absl::StatusOr<std::string> StringAt(std::string_view file, uint64_t start) {
  size_t end = file.find('\0', start);
  if (end == std::string_view::npos) {
    return InvalidArgumentErrorBuilder()
           << "a library's name past the file's end";
  }
  return std::string(file.substr(start, end - start));
}

absl::StatusOr<SharedLibrary> FindLibrary(
    std::string_view tree, std::span<const std::string_view> directories,
    const LibraryNeed &need) {
  for (std::string_view directory : directories) {
    std::string path = absl::StrCat(directory, "/", need.library);
    absl::StatusOr<std::string> contents =
        ReadFileToString(absl::StrCat(tree, "/", path));
    if (contents.ok()) {
      return SharedLibrary{.path = std::move(path),
                           .contents = *std::move(contents)};
    }
    if (!absl::IsNotFound(contents.status())) return contents.status();
  }
  return NotFoundErrorBuilder() << need.wanter << " needs " << need.library
                                << ", which is not in the tree";
}

}  // namespace

absl::StatusOr<std::vector<std::string>> NeededLibraries(
    std::string_view file) {
  std::vector<std::string> names;
  if (!IsElf64(file)) return names;
  auto header = Load<Elf64_Ehdr>(file);
  for (uint64_t i = 0; i < header.e_shnum; ++i) {
    ASSIGN_OR_RETURN(Elf64_Shdr section,
                     TableEntry<Elf64_Shdr>(file, header.e_shoff, i));
    if (section.sh_type != SHT_DYNAMIC) continue;
    ASSIGN_OR_RETURN(
        Elf64_Shdr strings,
        TableEntry<Elf64_Shdr>(file, header.e_shoff, section.sh_link));
    for (uint64_t j = 0; j < section.sh_size / sizeof(Elf64_Dyn); ++j) {
      ASSIGN_OR_RETURN(Elf64_Dyn entry,
                       TableEntry<Elf64_Dyn>(file, section.sh_offset, j));
      if (entry.d_tag != DT_NEEDED) continue;
      ASSIGN_OR_RETURN(names.emplace_back(),
                       StringAt(file, strings.sh_offset + entry.d_un.d_val));
    }
  }
  return names;
}

absl::StatusOr<std::optional<std::string>> Interpreter(std::string_view file) {
  if (!IsElf64(file)) return std::nullopt;
  auto header = Load<Elf64_Ehdr>(file);
  for (uint64_t i = 0; i < header.e_phnum; ++i) {
    ASSIGN_OR_RETURN(Elf64_Phdr segment,
                     TableEntry<Elf64_Phdr>(file, header.e_phoff, i));
    if (segment.p_type == PT_INTERP) return StringAt(file, segment.p_offset);
  }
  return std::nullopt;
}

absl::Status AddNeeds(std::string_view wanter, std::string_view contents,
                      std::vector<LibraryNeed> &needs) {
  ASSIGN_OR_RETURN(std::vector<std::string> libraries,
                   NeededLibraries(contents), _ << "in " << wanter);
  ASSIGN_OR_RETURN(std::optional<std::string> loader, Interpreter(contents),
                   _ << "in " << wanter);
  if (loader.has_value()) {
    libraries.push_back(loader->substr(loader->rfind('/') + 1));
  }
  for (std::string &library : libraries) {
    needs.push_back(
        {.wanter = std::string(wanter), .library = std::move(library)});
  }
  return absl::OkStatus();
}

absl::StatusOr<std::vector<SharedLibrary>> LibraryClosure(
    std::string_view tree, std::span<const std::string_view> directories,
    std::vector<LibraryNeed> needs, absl::btree_set<std::string> &found) {
  std::vector<SharedLibrary> libraries;
  while (!needs.empty()) {
    LibraryNeed need = std::move(needs.back());
    needs.pop_back();
    if (!found.insert(need.library).second) continue;
    ASSIGN_OR_RETURN(SharedLibrary library,
                     FindLibrary(tree, directories, need));
    RETURN_IF_ERROR(AddNeeds(need.library, library.contents, needs));
    libraries.push_back(std::move(library));
  }
  return libraries;
}

}  // namespace dcfs
