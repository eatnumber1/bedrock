// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/testonly/backing_adopt.h"

#include <utility>

#include "bedrock/backing_fd.h"
#include "bedrock/fd.h"

namespace bedrock {

BackingFd AdoptBacking(FileDescriptor fd) {
  return BackingAccess::Wrap(std::move(fd));
}

}  // namespace bedrock
