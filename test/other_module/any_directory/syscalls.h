// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No finding: `other` is this module's namespace (.bazelrc), its wrappers of
// system calls keep the names of the manual, and a call of bedrock's needs no
// Backing* twin.
#ifndef ANY_DIRECTORY_SYSCALLS_H_
#define ANY_DIRECTORY_SYSCALLS_H_

#include <cstddef>
#include <span>

#include "absl/status/statusor.h"
#include "bedrock/fd.h"
#include "bedrock/syscalls.h"

namespace other::syscalls {

inline absl::StatusOr<size_t> read(const bedrock::FileDescriptor &fd,
                                   std::span<std::byte> into) {
  return bedrock::syscalls::read(fd, into.data(), into.size());
}

}  // namespace other::syscalls

#endif  // ANY_DIRECTORY_SYSCALLS_H_
