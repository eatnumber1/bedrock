// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// A backing descriptor for a test whose descriptor some other call made (a
// btrfs subvolume fixture, an open through a FUSE mount). The library is
// testonly, which Bazel enforces: a shipped target cannot depend on it, so
// the shipped code has no way to call BackingAccess::Wrap through it.
#ifndef BEDROCK_TESTONLY_BACKING_ADOPT_H_
#define BEDROCK_TESTONLY_BACKING_ADOPT_H_

#include "bedrock/backing_fd.h"
#include "bedrock/fd.h"

namespace bedrock {

// `fd`, owned as a descriptor on the backing filesystem.
BackingFd AdoptBacking(FileDescriptor fd);

}  // namespace bedrock

#endif  // BEDROCK_TESTONLY_BACKING_ADOPT_H_
