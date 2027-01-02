// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The MD5 sum of a text, for the list of sums in a Debian package. It finds a
// file that changed by accident. It is no protection against anybody.
#ifndef DCFS_DEB_MD5_H_
#define DCFS_DEB_MD5_H_

#include <string>
#include <string_view>

namespace dcfs {

// The sum as md5sum(1) writes it: 32 hexadecimal digits.
std::string Md5Hex(std::string_view text);

}  // namespace dcfs

#endif  // DCFS_DEB_MD5_H_
