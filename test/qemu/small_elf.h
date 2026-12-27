// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef TEST_QEMU_SMALL_ELF_H_
#define TEST_QEMU_SMALL_ELF_H_

#include <string>
#include <string_view>
#include <vector>

namespace dcfs {

// For the tests of what reads programs: the least ELF64 file whose dynamic
// section needs `libraries`, with the header, the section, its strings and the
// section headers; then, if there is a `loader`, the segment that names it.
std::string SmallElf(const std::vector<std::string> &libraries,
                     std::string_view loader = "");

}  // namespace dcfs

#endif  // TEST_QEMU_SMALL_ELF_H_
