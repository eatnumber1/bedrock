// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "test/qemu/gzip_member.h"

#include <zconf.h>
#include <zlib.h>

#include <limits>
#include <string>
#include <string_view>

#include "absl/status/statusor.h"
#include "bedrock/status.h"

namespace dcfs {

absl::StatusOr<std::string> GzipMember(std::string_view bytes) {
  // 16 asks zlib for the gzip wrapper; 8 is its default memory level.
  constexpr int kGzipWindowBits = 16 + MAX_WBITS;
  constexpr int kMemoryLevel = 8;
  z_stream stream = {};
  if (deflateInit2(&stream, Z_BEST_SPEED, Z_DEFLATED, kGzipWindowBits,
                   kMemoryLevel, Z_DEFAULT_STRATEGY) != Z_OK) {
    return InternalErrorBuilder() << "zlib: deflateInit2 failed";
  }
  uLong bound = deflateBound(&stream, bytes.size());
  if (bound > std::numeric_limits<uInt>::max()) {
    deflateEnd(&stream);
    return InvalidArgumentErrorBuilder()
           << bytes.size() << " bytes are too many for one gzip member";
  }
  std::string member(bound, '\0');
  // zlib's byte type is unsigned char.
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): the same
  // bytes.
  const auto *input = reinterpret_cast<const Bytef *>(bytes.data());
  // zlib writes nothing to its input, though the type allows it.
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-const-cast): it is only read.
  stream.next_in = const_cast<Bytef *>(input);
  // The same byte type.
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): the same
  // bytes.
  stream.next_out = reinterpret_cast<Bytef *>(member.data());
  stream.avail_in = static_cast<uInt>(bytes.size());
  stream.avail_out = static_cast<uInt>(member.size());
  int done = deflate(&stream, Z_FINISH);
  member.resize(stream.total_out);
  if (deflateEnd(&stream) != Z_OK || done != Z_STREAM_END) {
    return InternalErrorBuilder() << "zlib: deflate failed with " << done;
  }
  return member;
}

}  // namespace dcfs
