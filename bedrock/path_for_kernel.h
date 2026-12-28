// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_PATH_FOR_KERNEL_H_
#define BEDROCK_PATH_FOR_KERNEL_H_

#include <linux/limits.h>

#include <string>
#include <string_view>

namespace bedrock {

// `path` with a NUL at its end, for a system call. Of a longer one it is the
// first PATH_MAX bytes, which the kernel refuses with ENAMETOOLONG as it would
// the whole (fs/namei.c:getname_flags, Linux v6.18). So the copy is small
// whatever the caller was given.
inline std::string PathForKernel(std::string_view path) {
  return std::string(path.substr(0, PATH_MAX));
}

}  // namespace bedrock

#endif  // BEDROCK_PATH_FOR_KERNEL_H_
