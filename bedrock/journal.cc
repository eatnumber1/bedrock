// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/journal.h"

#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>

#include <array>
#include <bit>
#include <cstdint>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>

#include "absl/algorithm/container.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "bedrock/fd.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/syscalls.h"
#include "bedrock/syscalls_process.h"

namespace bedrock {

void AddJournalField(std::string &entry, std::string_view name,
                     std::string_view value) {
  if (!absl::StrContains(value, '\n')) {
    absl::StrAppend(&entry, name, "=", value, "\n");
    return;
  }
  // Such a value has its size before it, little-endian.
  static_assert(std::endian::native == std::endian::little);
  std::array<char, sizeof(uint64_t)> size = {};
  Store(size, uint64_t{value.size()});
  absl::StrAppend(&entry, name, "\n",
                  std::string_view(size.data(), size.size()), value, "\n");
}

bool IsJournalStream(std::string_view journal_stream,
                     const struct stat &output) {
  std::pair<std::string_view, std::string_view> numbers =
      absl::StrSplit(journal_stream, absl::MaxSplits(':', 1));
  uint64_t device = 0;
  uint64_t inode = 0;
  return absl::SimpleAtoi(numbers.first, &device) &&
         absl::SimpleAtoi(numbers.second, &inode) && device == output.st_dev &&
         inode == output.st_ino;
}

absl::StatusOr<Journal> Journal::Connect(std::string_view socket) {
  struct sockaddr_un address = {};
  address.sun_family = AF_UNIX;
  if (socket.size() >= sizeof(address.sun_path)) {
    return InvalidArgumentErrorBuilder()
           << "the path of a socket can't be so long: " << socket;
  }
  absl::c_copy(socket, std::begin(address.sun_path));
  ASSIGN_OR_RETURN(FileDescriptor descriptor,
                   syscalls::socket(AF_UNIX, SOCK_DGRAM, 0));
  RETURN_IF_ERROR(syscalls::connect(
      descriptor, reinterpret_cast<const struct sockaddr &>(address),
      sizeof(address)));
  return Journal(std::move(descriptor));
}

absl::Status Journal::Send(std::string_view entry) {
  return syscalls::send(socket_, entry.data(), entry.size(), MSG_NOSIGNAL)
      .status();
}

}  // namespace bedrock
