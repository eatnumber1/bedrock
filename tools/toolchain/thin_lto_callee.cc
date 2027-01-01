// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/toolchain/thin_lto_callee.h"

namespace dcfs {

int CalledAcrossFiles(int number) { return number + 1; }

}  // namespace dcfs
