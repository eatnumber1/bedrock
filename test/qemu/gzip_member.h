// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef TEST_QEMU_GZIP_MEMBER_H_
#define TEST_QEMU_GZIP_MEMBER_H_

#include <string>
#include <string_view>

#include "absl/status/statusor.h"

namespace dcfs {

// `bytes` as one gzip member, compressed fast (gzip -1) and with no time in it:
// the same bytes give the same member.
absl::StatusOr<std::string> GzipMember(std::string_view bytes);

}  // namespace dcfs

#endif  // TEST_QEMU_GZIP_MEMBER_H_
