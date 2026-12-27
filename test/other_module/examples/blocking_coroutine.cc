// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "examples/blocking_coroutine.h"

#include "bedrock/blocking.h"
#include "bedrock/fd.h"
#include "bedrock/syscalls.h"

namespace other {
namespace {

bool Save(const bedrock::FileDescriptor &fd) {
  return bedrock::syscalls::fsync(fd).ok();
}

}  // namespace

Started Saves(int size) {
  bedrock::FileDescriptor fd;
  if (size > 0 && Save(fd)) {
    co_return;
  }
}

Started SavesOnPurpose(int size) {
  bedrock::FileDescriptor fd;
  if (size > 0 && bedrock::BlockOnPurpose("an example", [&fd] {
        return Save(fd);
      })) {
    co_return;
  }
}

}  // namespace other
