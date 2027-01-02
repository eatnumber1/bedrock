// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/testonly/trace_accesses.h"

#include "valgrind.h"

namespace bedrock {

void TraceAccesses(bool on) {
  // The request that third_party/valgrind/0001-lackey-switch-the-trace.patch
  // adds.
  // NOLINTBEGIN(cppcoreguidelines-pro-type-cstyle-cast): the macros' own.
  VALGRIND_DO_CLIENT_REQUEST_STMT(VG_USERREQ_TOOL_BASE('L', 'K'), on ? 1 : 0, 0,
                                  0, 0, 0);
  // NOLINTEND(cppcoreguidelines-pro-type-cstyle-cast)
}

}  // namespace bedrock
