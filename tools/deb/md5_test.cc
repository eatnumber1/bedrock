// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, and none tried: what MD5 is has no shorter statement than its
// steps, so a proof would compare the code with itself.
#include "tools/deb/md5.h"

#include <string>

#include "gtest/gtest.h"

namespace dcfs {
namespace {

// The length goes into the last block, if 8 bytes are left there: after 55
// bytes, and not after 56.
TEST(Md5Test, GivesTheSumsOfMd5sum) {
  // source: RFC 1321, A.5.
  EXPECT_EQ(Md5Hex(""), "d41d8cd98f00b204e9800998ecf8427e");
  EXPECT_EQ(Md5Hex("message digest"), "f96b697d7cb7938d525a2f31aaf161d0");
  // source: md5sum(1) of GNU coreutils.
  EXPECT_EQ(Md5Hex(std::string(55, 'a')), "ef1772b6dff9a122358552954ad0df65");
  EXPECT_EQ(Md5Hex(std::string(56, 'a')), "3b0c8ac703f828b04c6c197006d17218");
  EXPECT_EQ(Md5Hex(std::string(64, 'a')), "014842d480b571495a4a0363793f7367");
}

}  // namespace
}  // namespace dcfs
