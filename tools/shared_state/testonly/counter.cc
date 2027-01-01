// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/shared_state/testonly/counter.h"

namespace bedrock {

int Count() {
  static int count = 0;
  return ++count;
}

}  // namespace bedrock
