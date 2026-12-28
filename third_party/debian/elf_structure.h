// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef DCFS_THIRD_PARTY_DEBIAN_ELF_STRUCTURE_H_
#define DCFS_THIRD_PARTY_DEBIAN_ELF_STRUCTURE_H_

#include <cstdint>
#include <span>
#include <string_view>

#include "absl/status/statusor.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"

namespace dcfs {

// The Elf64_* structure at `offset` of the ELF file `elf`.
template <typename T>
absl::StatusOr<T> ElfStructureAt(std::string_view elf, uint64_t offset) {
  if (offset > elf.size() || elf.size() - offset < sizeof(T)) {
    return DataLossErrorBuilder() << "an ELF file cut short";
  }
  return Load<T>(std::span<const char>(elf).subspan(offset));
}

}  // namespace dcfs

#endif  // DCFS_THIRD_PARTY_DEBIAN_ELF_STRUCTURE_H_
