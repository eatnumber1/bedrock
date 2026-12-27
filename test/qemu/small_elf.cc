// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "test/qemu/small_elf.h"

#include <elf.h>

#include <algorithm>
#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/strings/str_cat.h"
#include "bedrock/span_of.h"

namespace dcfs {
namespace {

template <typename T>
void Append(std::string &file, const T &value) {
  size_t at = file.size();
  file.resize(at + sizeof(T));
  Store(std::span<char>(file).subspan(at), value);
}

}  // namespace

std::string SmallElf(const std::vector<std::string> &libraries,
                     std::string_view loader) {
  std::string strings(1, '\0');
  std::string dynamic;
  // An entry that names no library.
  Append(dynamic, Elf64_Dyn{.d_tag = DT_STRSZ, .d_un = {.d_val = 1}});
  for (const std::string &library : libraries) {
    Append(dynamic,
           Elf64_Dyn{.d_tag = DT_NEEDED, .d_un = {.d_val = strings.size()}});
    absl::StrAppend(&strings, library, std::string_view("\0", 1));
  }
  Elf64_Ehdr header = {};
  std::ranges::copy(std::string_view(ELFMAG), header.e_ident);
  header.e_ident[EI_CLASS] = ELFCLASS64;
  header.e_shoff = sizeof(header) + dynamic.size() + strings.size();
  header.e_shentsize = sizeof(Elf64_Shdr);
  constexpr int kSections = 3;
  header.e_shnum = kSections;
  Elf64_Shdr dynamic_section = {};
  dynamic_section.sh_type = SHT_DYNAMIC;
  dynamic_section.sh_offset = sizeof(header);
  dynamic_section.sh_size = dynamic.size();
  dynamic_section.sh_link = 2;
  Elf64_Shdr string_section = {};
  string_section.sh_type = SHT_STRTAB;
  string_section.sh_offset = sizeof(header) + dynamic.size();
  string_section.sh_size = strings.size();
  std::string file;
  Append(file, header);
  absl::StrAppend(&file, dynamic, strings);
  Append(file, Elf64_Shdr{});
  Append(file, dynamic_section);
  Append(file, string_section);
  if (loader.empty()) return file;
  Elf64_Phdr segment = {};
  segment.p_type = PT_INTERP;
  segment.p_offset = file.size() + sizeof(segment);
  header.e_phoff = file.size();
  header.e_phnum = 1;
  Store(std::span<char>(file), header);
  Append(file, segment);
  absl::StrAppend(&file, loader, std::string_view("\0", 1));
  return file;
}

}  // namespace dcfs
