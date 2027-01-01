// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// For thin_lto_test.
#ifndef TOOLS_TOOLCHAIN_THIN_LTO_CALLEE_H_
#define TOOLS_TOOLCHAIN_THIN_LTO_CALLEE_H_

namespace dcfs {

// One more than `number`.
int CalledAcrossFiles(int number);

}  // namespace dcfs

#endif  // TOOLS_TOOLCHAIN_THIN_LTO_CALLEE_H_
