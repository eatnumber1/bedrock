// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The list of the installed packages, which dpkg keeps in /var/lib/dpkg/status.
#ifndef DCFS_THIRD_PARTY_DEBIAN_DPKG_STATUS_H_
#define DCFS_THIRD_PARTY_DEBIAN_DPKG_STATUS_H_

#include <string>
#include <string_view>

#include "absl/status/statusor.h"

namespace dcfs {

// The list, from a tar of what the packages' control.tar files hold, one after
// another. Each file `control` in it is a package's; a tar without one is an
// error.
absl::StatusOr<std::string> DpkgStatus(std::string_view controls);

}  // namespace dcfs

#endif  // DCFS_THIRD_PARTY_DEBIAN_DPKG_STATUS_H_
