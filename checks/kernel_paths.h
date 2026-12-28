// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// How a text cites the kernel (docs/rules/style/kernel-citation-form.md).
#ifndef GROUNDRULES_CHECKS_KERNEL_PATHS_H_
#define GROUNDRULES_CHECKS_KERNEL_PATHS_H_

#include <string>
#include <string_view>

#include "absl/container/btree_set.h"

namespace groundrules {

// Whether to refuse the line of a citation of the kernel.
enum class KernelLines { kRefused, kAllowed };

// Whether `line` cites a line of the kernel's source, or a file below a
// directory where a developer keeps it. QEMU has a few directories of the same
// names, so a line of one of those is fine if the version that follows it, on
// `line` or on `next`, is QEMU's, as `QEMU vX.Y.Z`.
bool HasBadKernelCitation(std::string_view line, std::string_view next,
                          KernelLines lines);

// The files of the kernel that `text` cites, each with the function that
// follows it if one does, as `fs/stat.c:generic_fillattr`.
absl::btree_set<std::string> KernelFactsCited(std::string_view text);

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_KERNEL_PATHS_H_
