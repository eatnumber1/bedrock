// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// That an action in a virtual machine of BuildBuddy (user_namespace.bzl) has no
// network.
#include <netinet/in.h>
#include <sys/socket.h>

#include <cerrno>

#include "bedrock/fd.h"
#include "bedrock/status.h"
#include "bedrock/syscalls_process.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

// udp(7): connect(2) of a datagram socket sends nothing. It asks for a route,
// and only a machine with a network has one to this address, which RFC 5737
// gives to no one (192.0.2.1).
// No proof, and none tried: it is BuildBuddy that gives the machine a network
// or none, and a proof of ours has no BuildBuddy.
TEST(UserNamespaceTest, AVirtualMachineHasNoNetwork) {
  sockaddr_in address = {};
  address.sin_family = AF_INET;
  address.sin_port = htons(9);
  address.sin_addr.s_addr = htonl(0xC0000201);
  ASSERT_OK_AND_ASSIGN(FileDescriptor socket,
                       syscalls::socket(AF_INET, SOCK_DGRAM, 0));
  EXPECT_EQ(StatusToErrno(syscalls::connect(
                socket, reinterpret_cast<const sockaddr &>(address),
                sizeof(address))),
            ENETUNREACH);
}

}  // namespace
}  // namespace bedrock
