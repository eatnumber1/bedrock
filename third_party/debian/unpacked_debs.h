// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The files of Debian packages in a directory, for debian_tree (debian.bzl).
#ifndef DCFS_THIRD_PARTY_DEBIAN_UNPACKED_DEBS_H_
#define DCFS_THIRD_PARTY_DEBIAN_UNPACKED_DEBS_H_

#include <span>
#include <string>
#include <string_view>

#include "absl/status/status.h"

namespace dcfs {

// Writes the entries of the tar files at the paths `tars` below `directory`,
// which is empty, those of a later one over an earlier one's. What is at or
// below a path of `exclude` ("usr/share/doc") is left out. The files are the
// caller's, who may read and write each and enter each directory; the other
// permissions are the tar's.
absl::Status UnpackDebs(std::span<const std::string> tars,
                        std::span<const std::string> exclude,
                        std::string_view directory);

}  // namespace dcfs

#endif  // DCFS_THIRD_PARTY_DEBIAN_UNPACKED_DEBS_H_
